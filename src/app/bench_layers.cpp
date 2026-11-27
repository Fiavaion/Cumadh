#include "app/bench_layers.h"

#include "app/layer_controller.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/smoke_test.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/bvh/level_bvh.h"
#include "core/json/json.h"
#include "core/math/stats.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "core/undo/layer_commands.h"
#include "core/undo/undo_stack.h"
#include "sculpt/stroke_worker.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <numbers>
#include <string>

namespace cumadh::app {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kWarmupFrames = 10;
constexpr int kTimeoutMs = 1'800'000;
constexpr int kSettleMs = 30;       // between toggles, so each is measured on its own
constexpr int kFrameWaitMs = 2000;  // a patch not shown after this: fail
constexpr double kBudgetMs = 100.0; // PRD M3
// A timing target counts as met within 10 % of it (PRD §5, user decision 2026-11-27).
constexpr double kTolerance = 1.10;
constexpr float kReliefHeight = 0.01f;

double rounded(double value, int decimals = 3) {
    const double scale = std::pow(10.0, decimals);
    return std::round(value * scale) / scale;
}

json::Value summaryJson(const std::vector<double>& ms) {
    const Summary s = summarize(ms);
    return json::Object{{"count", static_cast<double>(ms.size())},
                        {"p50", rounded(s.p50)},
                        {"p95", rounded(s.p95)},
                        {"max", rounded(s.max)},
                        {"mean", rounded(s.mean)}};
}

// Where `p` lies around the torus ring, 0 to 1.
float ringFraction(Vec3 p) {
    const float angle = std::atan2(p.z, p.x); // -pi..pi
    return (angle + std::numbers::pi_v<float>) / (2.0f * std::numbers::pi_v<float>);
}

} // namespace

LayerBenchmark::LayerBenchmark(MainWindow* window, const LayerBenchOptions& options)
    : m_window(window), m_options(options) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] { fail(QStringLiteral("timed out")); });
    m_poller.setTimerType(Qt::PreciseTimer);
    m_poller.setInterval(1);
    connect(&m_poller, &QTimer::timeout, this, &LayerBenchmark::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &LayerBenchmark::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this,
            [this](const QString& message) { fail(QStringLiteral("renderer: ") + message); });
}

void LayerBenchmark::start() {
    m_watchdog.start(kTimeoutMs);
    // FIFO presentation paces the render thread at the display's rate: use the fastest.
    QScreen* fastest = nullptr;
    for (QScreen* screen : QGuiApplication::screens()) {
        if (fastest == nullptr || screen->refreshRate() > fastest->refreshRate()) {
            fastest = screen;
        }
    }
    if (fastest != nullptr && fastest != m_window->screen()) {
        m_window->move(fastest->availableGeometry().topLeft() + QPoint(40, 40));
    }
    m_window->viewport()->requestUpdate();
}

void LayerBenchmark::onFramePresented() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    switch (m_stage) {
    case Stage::WaitingForRenderer:
        if (viewport->rendererRunning()) {
            m_stage = Stage::Done; // no re-entry while building
            QTimer::singleShot(0, this, &LayerBenchmark::load);
        } else {
            viewport->requestUpdate();
        }
        return;
    case Stage::WarmingUp:
        if (++m_frame < kWarmupFrames) {
            viewport->requestUpdate();
            return;
        }
        viewport->takePatchLatencies(); // start from none
        m_refreshHz = m_window->screen() != nullptr ? m_window->screen()->refreshRate() : 0.0;
        m_stage = Stage::Toggling;
        QTimer::singleShot(0, this, &LayerBenchmark::toggleNext);
        return;
    default: return;
    }
}

void LayerBenchmark::load() {
    const uint64_t perBaseQuad = uint64_t{1} << (2 * kLevel);
    const uint64_t baseQuads = (m_options.minimumFaces + perBaseQuad - 1) / perBaseQuad;
    const auto segments =
        static_cast<uint32_t>(std::max(3.0, std::ceil(std::sqrt(static_cast<double>(baseQuads)))));
    m_baseQuads = segments * segments;

    auto started = Clock::now();
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"torus", makeTorus(segments, segments, 1.0f, 1.0f / 3.0f), true});
    MultiresMesh& mesh = scene->objects.front().mesh;
    for (int k = 1; k <= kLevel; ++k) {
        const AddLevelResult added = mesh.addLevel();
        if (added.status != AddLevelStatus::Added) {
            fail(QStringLiteral("level %1 could not be added: %2")
                     .arg(k)
                     .arg(QString::fromStdString(added.error)));
            return;
        }
    }
    m_buildSeconds = std::chrono::duration<double>(Clock::now() - started).count();
    m_faces = mesh.active().faceCount();

    // Ten layers, each a band of relief along m_options.band of the ring (15 %: bands
    // overlapping by half).
    started = Clock::now();
    {
        UndoStack setup; // the commands are the only way to add layers; this history is dropped
        const Mesh& level = mesh.active();
        const std::vector<TangentFrame>& frames = mesh.levelData(kLevel).frames;
        for (int i = 0; i < kLayers; ++i) {
            auto add = std::make_unique<AddLayerCommand>(mesh, kLevel, "Layer " + std::to_string(i + 1));
            AddLayerCommand* command = add.get();
            if (!setup.execute(std::move(add))) {
                fail(QStringLiteral("layer %1 could not be added").arg(i + 1));
                return;
            }
            const float first = static_cast<float>(i) * 0.1f;
            std::vector<uint32_t> vertices;
            std::vector<Vec3> positions;
            for (uint32_t v = 0; v < level.positions.size(); ++v) {
                const Vec3 p = level.positions[v];
                const float along = std::fmod(ringFraction(p) - first + 1.0f, 1.0f);
                if (along < m_options.band) {
                    vertices.push_back(v);
                    const float wave =
                        std::sin(200.0f * p.x + 37.0f * static_cast<float>(i)) * std::sin(200.0f * p.z);
                    positions.push_back(p + frames[v].normal * (kReliefHeight * wave));
                }
            }
            if (!mesh.setPositions(kLevel, vertices, positions, command->id())) {
                fail(QStringLiteral("layer %1 could not be sculpted").arg(i + 1));
                return;
            }
            m_ids.push_back(command->id());
            m_layerVertices.push_back(
                mesh.layers(kLevel).find(command->id())->offsets.nonZeroVertices().size());
        }
        setup.clear();
    }
    m_layerSeconds = std::chrono::duration<double>(Clock::now() - started).count();

    QString error;
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->setScene(scene, &error)) {
        fail(error);
        return;
    }
    m_startPositions = mesh.active().positions;
    if (LevelBvh* bvh = mesh.levelBvh(kLevel)) {
        bvh->takeDirtyLeaves(); // the sculpting above is on the GPU with the whole level
    }
    render::DisplayOptions options = viewport->displayOptions();
    options.wireframe = false;
    viewport->setDisplayOptions(options);
    viewport->camera().yaw = 0.0f;
    viewport->camera().pitch = -0.9f;
    viewport->frameAll();
    spdlog::info(
        "Layer benchmark: level {} of a {}-quad torus, {} faces, built in {:.1f} s; {} layers in {:.1f} s",
        kLevel, m_baseQuads, m_faces, m_buildSeconds, kLayers, m_layerSeconds);
    m_stage = Stage::WarmingUp;
    m_frame = 0;
    viewport->requestUpdate();
}

void LayerBenchmark::toggleNext() {
    if (m_finished) {
        return;
    }
    if (m_toggle == m_options.toggles) {
        m_stage = Stage::Done;
        report();
        return;
    }
    const uint32_t id = m_ids[static_cast<std::size_t>(m_toggle % kLayers)];
    const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
    const bool visible = !mesh.layers(kLevel).find(id)->visible;
    m_requestedNs = sculpt::steadyNowNs();
    m_waitingForJob = true;
    m_window->layers()->setVisible(id, visible); // the Layers panel's check box path
    m_poller.start();
}

void LayerBenchmark::poll() {
    VulkanViewport* viewport = m_window->viewport();
    const double sinceMs = static_cast<double>(sculpt::steadyNowNs() - m_requestedNs) / 1e6;
    if (m_waitingForJob) {
        if (m_window->levels()->busy()) {
            return;
        }
        m_waitingForJob = false;
        m_jobs.push_back(sinceMs);
    }
    const std::vector<double> latencies = viewport->takePatchLatencies();
    if (latencies.empty()) {
        if (sinceMs > kFrameWaitMs) {
            fail(QStringLiteral("toggle %1 was not shown within %2 ms").arg(m_toggle).arg(kFrameWaitMs));
        }
        return;
    }
    m_poller.stop();
    m_latencies.push_back(latencies.back());
    ++m_toggle;
    QTimer::singleShot(kSettleMs, this, &LayerBenchmark::toggleNext);
}

void LayerBenchmark::report() {
    const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
    const std::vector<Vec3>& positions = mesh.active().positions;
    const bool allVisible = std::all_of(mesh.layers(kLevel).layers.begin(), mesh.layers(kLevel).layers.end(),
                                        [](const SculptLayer& layer) { return layer.visible; });
    // Every layer shown again (an even number of toggles of each): the level must be
    // what it was, bit for bit.
    const bool restored = !allVisible || (positions.size() == m_startPositions.size() &&
                                          std::memcmp(positions.data(), m_startPositions.data(),
                                                      positions.size() * sizeof(Vec3)) == 0);
    const Summary latency = summarize(m_latencies);
    json::Array perLayer;
    for (const uint64_t count : m_layerVertices) {
        perLayer.push_back(static_cast<double>(count));
    }
    const json::Value result =
        json::Object{{"benchmark", "cumadh --bench-layers"},
                     {"version", CUMADH_VERSION},
                     {"mesh", json::Object{{"base", "torus of " + std::to_string(m_baseQuads) + " quads"},
                                           {"level", static_cast<double>(kLevel)},
                                           {"faces", static_cast<double>(m_faces)},
                                           {"vertices", static_cast<double>(positions.size())},
                                           {"buildSeconds", rounded(m_buildSeconds, 2)}}},
                     {"layers", json::Object{{"count", static_cast<double>(kLayers)},
                                             {"bandOfRing", rounded(m_options.band, 2)},
                                             {"verticesPerLayer", perLayer},
                                             {"sculptSeconds", rounded(m_layerSeconds, 2)},
                                             {"bytes", static_cast<double>(mesh.layers(kLevel).byteSize())}}},
                     {"toggles", static_cast<double>(m_toggle)},
                     {"displayRefreshHz", rounded(m_refreshHz, 1)},
                     {"viewportPixels", json::Array{static_cast<double>(m_window->viewport()->width()),
                                                    static_cast<double>(m_window->viewport()->height())}},
                     {"toggleToFrameSubmittedMs", summaryJson(m_latencies)},
                     {"toggleToCommandDoneMs", summaryJson(m_jobs)},
                     {"budgetMs", kBudgetMs},
                     {"tolerancePercent", 10},
                     {"meetsBudgetAtP95", !m_latencies.empty() && latency.p95 < kBudgetMs * kTolerance},
                     {"restoredBitExactly",
                      allVisible ? json::Value(restored) : json::Value("not checked: layers left hidden")},
                     {"validationErrors", validationErrorCount()}};
    const std::string text = json::write(result);
    std::fputs(text.c_str(), stdout);
    std::fflush(stdout);
    spdlog::info("Layer benchmark result:\n{}", text);
    if (!restored) {
        fail(QStringLiteral("after the toggles the level is not what it was, bit for bit"));
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    const SmokeResult exit = validationErrorCount() > 0 ? SmokeResult::ValidationErrors : SmokeResult::Pass;
    QCoreApplication::exit(static_cast<int>(exit));
}

void LayerBenchmark::fail(const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_poller.stop();
    m_watchdog.stop();
    reportSmokeResult(SmokeResult::ImportFailed, QStringLiteral("FAIL, bench-layers: ") + message);
    QCoreApplication::exit(static_cast<int>(SmokeResult::ImportFailed));
}

} // namespace cumadh::app
