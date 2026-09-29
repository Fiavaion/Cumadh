#include "app/bench_dab.h"

#include "app/main_window.h"
#include "app/smoke_test.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/json/json.h"
#include "core/math/bounds.h"
#include "core/math/stats.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"

#include <QCoreApplication>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace cre::app {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kWarmupFrames = 10;
constexpr int kTimeoutMs = 1'800'000;     // building a 41 M-face level takes most of a minute
constexpr uint64_t kLargestBase = 10'000; // quads
constexpr float kRadiusOfDiagonal = 0.02f;
constexpr float kDabHeight = 0.004f; // of the diagonal, per dab
constexpr double kBudgetMs = 16.0;   // PRD §5

double millisecondsSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

double rounded(double value, int decimals = 3) {
    const double scale = std::pow(10.0, decimals);
    return std::round(value * scale) / scale;
}

json::Value summaryJson(const std::vector<double>& ms) {
    const Summary s = summarize(ms);
    return json::Object{
        {"p50", rounded(s.p50)}, {"p95", rounded(s.p95)}, {"max", rounded(s.max)}, {"mean", rounded(s.mean)}};
}

} // namespace

DabBenchmark::DabBenchmark(MainWindow* window, const DabBenchOptions& options)
    : m_window(window), m_options(options) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] { fail(QStringLiteral("timed out")); });
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &DabBenchmark::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this,
            [this](const QString& message) { fail(QStringLiteral("renderer: ") + message); });
}

void DabBenchmark::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->viewport()->requestUpdate();
}

void DabBenchmark::onFramePresented() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    switch (m_stage) {
    case Stage::WaitingForRenderer:
        if (viewport->rendererRunning()) {
            m_stage = Stage::Done; // no re-entry while building
            QTimer::singleShot(0, this, &DabBenchmark::load);
        } else {
            viewport->requestUpdate();
        }
        return;
    case Stage::WarmingUp:
        if (++m_frame < kWarmupFrames) {
            viewport->requestUpdate();
            return;
        }
        if (!viewport->setFrameTiming(true)) {
            spdlog::warn("GPU timestamps unavailable; frame times will be missing");
        }
        viewport->takePatchUploadTimes(); // start from none
        m_stage = Stage::Measuring;
        QTimer::singleShot(0, this, &DabBenchmark::dab);
        return;
    case Stage::Measuring:
        // The frame showing the last dab: the next dab, or the report.
        if (m_dab < m_options.dabs) {
            QTimer::singleShot(0, this, &DabBenchmark::dab);
        } else {
            m_stage = Stage::Done;
            QTimer::singleShot(0, this, &DabBenchmark::report);
        }
        return;
    case Stage::Done: return;
    }
}

void DabBenchmark::load() {
    // The level: the first one at which a base of at most kLargestBase quads reaches
    // the face count, and the smallest square torus base that does it there.
    int level = 1;
    while (kLargestBase << (2 * level) < m_options.minimumFaces) {
        ++level;
    }
    const uint64_t baseQuads = (m_options.minimumFaces + (1ull << (2 * level)) - 1) >> (2 * level);
    const auto segments =
        static_cast<uint32_t>(std::max(3.0, std::ceil(std::sqrt(static_cast<double>(baseQuads)))));
    m_level = level;
    m_baseQuads = segments * segments;

    const auto started = Clock::now();
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"torus", makeTorus(segments, segments, 1.0f, 1.0f / 3.0f), true});
    MultiresMesh& mesh = scene->objects.front().mesh;
    for (int k = 1; k <= level; ++k) {
        const AddLevelResult added = mesh.addLevel();
        if (added.status != AddLevelStatus::Added) {
            fail(QStringLiteral("level %1 could not be added: %2")
                     .arg(k)
                     .arg(QString::fromStdString(added.error)));
            return;
        }
    }
    m_buildSeconds = millisecondsSince(started) / 1000.0;
    const auto uploadStarted = Clock::now();
    QString error;
    if (!m_window->viewport()->setScene(scene, &error)) {
        fail(error);
        return;
    }
    m_uploadSeconds = millisecondsSince(uploadStarted) / 1000.0;
    m_radius = boundsOf(mesh.active().positions).radius() * 2.0f * kRadiusOfDiagonal;
    spdlog::info(
        "Dab benchmark: level {} of a {}-quad torus, {} faces, built in {:.1f} s, uploaded in {:.1f} s",
        level, m_baseQuads, mesh.active().faceCount(), m_buildSeconds, m_uploadSeconds);

    render::DisplayOptions options = m_window->viewport()->displayOptions();
    options.wireframe = false;
    m_window->viewport()->setDisplayOptions(options);
    m_stage = Stage::WarmingUp;
    m_frame = 0;
    m_window->viewport()->requestUpdate();
}

// One dab (see the header), timed phase by phase.
void DabBenchmark::dab() {
    VulkanViewport* viewport = m_window->viewport();
    MultiresMesh& mesh = viewport->sharedScene()->objects.front().mesh;
    const std::size_t level = mesh.activeLevel();
    DabTimes times;

    // Along a third of the ring on the side facing the camera: each ray runs from the eye
    // towards the tube's centre line, so it always crosses the surface.
    const float along = static_cast<float>(m_dab) / static_cast<float>(std::max(1, m_options.dabs - 1));
    const float angle = 0.5f + 2.0f * along; // radians around the ring
    const Vec3 eye = viewport->camera().eye();
    const Ray ray{eye, normalize(Vec3{std::cos(angle), 0.0f, std::sin(angle)} - eye)};
    auto start = Clock::now();
    const std::optional<RayHit> hit = mesh.raycast(ray);
    times.raycast = millisecondsSince(start);
    ++m_dab;
    if (!hit) {
        fail(QStringLiteral("dab %1 missed the mesh").arg(m_dab));
        return;
    }

    start = Clock::now();
    std::vector<GatherHit> gathered;
    mesh.gather(hit->point, m_radius, gathered);
    times.gather = millisecondsSince(start);

    start = Clock::now();
    const std::vector<Vec3>& positions = mesh.level(level).positions;
    const std::vector<TangentFrame>& frames = mesh.levelData(level).frames;
    const float height = kDabHeight * m_radius / kRadiusOfDiagonal;
    std::vector<uint32_t> vertices(gathered.size());
    std::vector<Vec3> moved(gathered.size());
    for (std::size_t i = 0; i < gathered.size(); ++i) {
        const float s = gathered[i].distance / m_radius;
        vertices[i] = gathered[i].vertex;
        moved[i] = positions[gathered[i].vertex] +
                   frames[gathered[i].vertex].normal * (height * (1 - s * s) * (1 - s * s));
    }
    times.displace = millisecondsSince(start);

    start = Clock::now();
    if (!mesh.setPositions(level, vertices, moved)) {
        fail(QStringLiteral("dab %1 could not move its vertices").arg(m_dab));
        return;
    }
    times.apply = millisecondsSince(start);

    start = Clock::now();
    LevelBvh& bvh = *mesh.levelBvh(level);
    auto patch =
        std::make_shared<VertexPatch>(makeVertexPatch(mesh.level(level), bvh, bvh.takeDirtyLeaves()));
    times.normals = millisecondsSince(start);
    times.vertices = vertices.size();
    times.patchVertices = patch->positions.size();
    m_times.push_back(times);
    viewport->postVertexPatch(0, std::move(patch)); // asks for the frame that shows it
}

void DabBenchmark::report() {
    VulkanViewport* viewport = m_window->viewport();
    const std::vector<double> uploads = viewport->takePatchUploadTimes();
    const std::vector<double> gpuFrames = viewport->takeGpuFrameTimes();
    viewport->setFrameTiming(false);
    if (uploads.size() != m_times.size()) {
        spdlog::warn("{} dabs but {} patch uploads: some frames carried two dabs", m_times.size(),
                     uploads.size());
    }

    std::vector<double> raycast, gather, displace, apply, normals, edit, latency, dabVertices, patchVertices;
    for (std::size_t i = 0; i < m_times.size(); ++i) {
        const DabTimes& t = m_times[i];
        raycast.push_back(t.raycast);
        gather.push_back(t.gather);
        displace.push_back(t.displace);
        apply.push_back(t.apply);
        normals.push_back(t.normals);
        const double cpu = t.raycast + t.gather + t.displace + t.apply + t.normals;
        edit.push_back(cpu);
        latency.push_back(cpu + (i < uploads.size() ? uploads[i] : 0.0));
        dabVertices.push_back(static_cast<double>(t.vertices));
        patchVertices.push_back(static_cast<double>(t.patchVertices));
    }
    const MultiresMesh& mesh = viewport->scene()->objects.front().mesh;
    const Summary latencySummary = summarize(latency);
    const json::Value result = json::Object{
        {"benchmark", "cre --bench-dab"},
        {"version", CRE_VERSION},
        {"mesh",
         json::Object{{"base", "torus of " + std::to_string(m_baseQuads) + " quads"},
                      {"level", static_cast<double>(m_level)},
                      {"faces", static_cast<double>(mesh.active().faceCount())},
                      {"vertices", static_cast<double>(mesh.active().vertexCount())},
                      {"bvhLeaves", static_cast<double>(mesh.levelBvh(mesh.activeLevel())->leaves().size())},
                      {"buildSeconds", rounded(m_buildSeconds, 2)},
                      {"uploadSeconds", rounded(m_uploadSeconds, 2)}}},
        {"dab", json::Object{{"count", static_cast<double>(m_times.size())},
                             {"radius", "2 % of the bounding box diagonal"},
                             {"verticesMoved", summaryJson(dabVertices)},
                             {"verticesPatched", summaryJson(patchVertices)}}},
        {"phasesMs", json::Object{{"raycast", summaryJson(raycast)},
                                  {"gather", summaryJson(gather)},
                                  {"displace", summaryJson(displace)},
                                  {"apply", summaryJson(apply)},
                                  {"normals", summaryJson(normals)},
                                  {"upload", summaryJson(uploads)},
                                  {"gpuFrame", summaryJson(gpuFrames)}}},
        {"cpuEditMs", summaryJson(edit)},
        {"latencyMs", summaryJson(latency)},
        {"budgetMs", kBudgetMs},
        {"meetsBudgetAtP95", latencySummary.p95 <= kBudgetMs},
        {"validationErrors", validationErrorCount()}};
    const std::string text = json::write(result);
    std::fputs(text.c_str(), stdout);
    std::fflush(stdout);
    spdlog::info("Dab benchmark result:\n{}", text);

    m_finished = true;
    m_watchdog.stop();
    const SmokeResult exit = validationErrorCount() > 0 ? SmokeResult::ValidationErrors : SmokeResult::Pass;
    QCoreApplication::exit(static_cast<int>(exit));
}

void DabBenchmark::fail(const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    reportSmokeResult(SmokeResult::ImportFailed, QStringLiteral("FAIL, bench-dab: ") + message);
    QCoreApplication::exit(static_cast<int>(SmokeResult::ImportFailed));
}

} // namespace cre::app
