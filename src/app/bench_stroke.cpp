#include "app/bench_stroke.h"

#include "app/bench_pacing.h"
#include "app/bench_pen.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/smoke_test.h"
#include "app/stencil_controller.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/json/json.h"
#include "core/math/bounds.h"
#include "core/math/stats.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "platform/process_memory.h"
#include "sculpt/stroke_engine.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

// Qt's own input entry point for synthetic mouse events (LESSON-TEST-002), as the
// navigation smoke test uses it.
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kWarmupFrames = 10;
constexpr int kTimeoutMs = 1'800'000;
constexpr uint64_t kLargestBase = 10'000; // quads
constexpr float kRadiusOfDiagonal = 0.02f;
constexpr float kStrokeArc = 1.2f; // radians of the ring per stroke
constexpr float kLookDown = -0.9f; // camera pitch, radians
constexpr double kBudgetMs = 16.0; // PRD §5
// A timing target counts as met within 10 % of it (PRD §5, user decision 2026-11-27).
constexpr double kTolerance = 1.10;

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

// The pixel `point` is seen at (perspective camera), the inverse of rayThroughPixel.
QPointF pixelOf(const Camera& camera, Vec3 point, QSize viewport) {
    const Vec3 d = point - camera.eye();
    const float depth = dot(d, camera.forward());
    const float tanHalf = std::tan(camera.fieldOfViewY * 0.5f);
    const float aspect =
        static_cast<float>(viewport.width()) / static_cast<float>(std::max(viewport.height(), 1));
    const float ndcX = dot(d, camera.right()) / (depth * tanHalf * aspect);
    const float ndcY = dot(d, camera.up()) / (depth * tanHalf);
    return {(ndcX + 1.0f) * 0.5f * viewport.width(), (1.0f - ndcY) * 0.5f * viewport.height()};
}

// The top of the torus tube (ring radius 1, tube 1/3) at `angle` around the ring.
Vec3 ringTop(float angle) { return Vec3{std::cos(angle), 1.0f / 3.0f, std::sin(angle)}; }

} // namespace

StrokeBenchmark::StrokeBenchmark(MainWindow* window, const StrokeBenchOptions& options)
    : m_window(window), m_options(options) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] { fail(QStringLiteral("timed out")); });
    connect(&m_pen, &BenchPenClock::tick, this, &StrokeBenchmark::tick);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &StrokeBenchmark::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this,
            [this](const QString& message) { fail(QStringLiteral("renderer: ") + message); });
    connect(m_window->levels(), &LevelController::busyChanged, this, [this](bool busy) {
        if (!busy && m_stage == Stage::Undoing) {
            QTimer::singleShot(0, this, &StrokeBenchmark::undoNext);
        }
    });
}

void StrokeBenchmark::start() {
    m_watchdog.start(kTimeoutMs);
    // Under FIFO presentation the display paces the render thread, and under MAILBOX the
    // thread paces itself by the screen's rate (ADR-032): measure on the fastest screen, or
    // the one --bench-screen names.
    QScreen* target = benchScreen(m_options.screen);
    if (target == nullptr) {
        // From the event loop: start() runs before it, where exit() would be lost.
        const QString message = QStringLiteral("no screen matches --bench-screen %1 (screens: %2)")
                                    .arg(m_options.screen, screenList());
        QTimer::singleShot(0, this, [this, message] { fail(message); });
        return;
    }
    if (target != m_window->screen()) {
        const QRect area = target->availableGeometry();
        m_window->move(area.topLeft() + QPoint(40, 40));
    }
    m_refreshHz = m_window->screen() != nullptr ? m_window->screen()->refreshRate() : 0.0;
    m_window->viewport()->requestUpdate();
}

void StrokeBenchmark::onFramePresented() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    switch (m_stage) {
    case Stage::WaitingForRenderer:
        if (viewport->rendererRunning()) {
            m_stage = Stage::Done; // no re-entry while building
            QTimer::singleShot(0, this, &StrokeBenchmark::load);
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
        viewport->takePatchUploadTimes();
        viewport->takePatchQueueTimes();
        viewport->takePatchComputeTimes();
        viewport->takeFrameStages();
        m_refreshHz = m_window->screen() != nullptr ? m_window->screen()->refreshRate() : m_refreshHz;
        if (const auto memory = platform::processMemory()) {
            m_faultsBefore = memory->pageFaults;
            m_residentBefore = memory->residentBytes;
        }
        if (const auto system = platform::systemMemory()) {
            m_availableBefore = system->availableBytes;
        }
        m_strokingStarted = Clock::now();
        m_stage = Stage::Stroking;
        m_pen.start(std::chrono::microseconds(1'000'000 / kSampleRateHz));
        return;
    default: return;
    }
}

void StrokeBenchmark::load() {
    // A base of up to about 10 000 quads: 5 M faces is level 5 of a 70 x 70 torus, 40 M
    // is level 6 of a 99 x 99 one.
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
    m_buildSeconds = std::chrono::duration<double>(Clock::now() - started).count();
    QString error;
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->setScene(scene, &error)) {
        fail(error);
        return;
    }
    m_startPositions = mesh.active().positions;
    render::DisplayOptions options = viewport->displayOptions();
    options.wireframe = false;
    viewport->setDisplayOptions(options);
    viewport->camera().yaw = 0.0f;
    viewport->camera().pitch = kLookDown;
    viewport->frameAll();

    // Brush: Sculpt, radius 2 % of the diagonal where the strokes run.
    const float radius = boundsOf(mesh.active().positions).radius() * 2.0f * kRadiusOfDiagonal;
    const float pixel = sculpt::worldUnitsPerPixelAt(viewport->camera(), ringTop(-1.5708f),
                                                     static_cast<float>(viewport->height()));
    m_brushPixels = radius / pixel;
    StrokeController* strokes = m_window->strokes();
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    strokes->setSize(m_brushPixels);
    if (!m_options.stamp.isEmpty()) { // §5: the brush's stamp
        sculpt::StampOptions stamp;
        stamp.enabled = true;
        stamp.image = m_options.stamp.toStdString();
        stamp.rotation = sculpt::StampRotation::FollowStroke;
        strokes->setStamp(stamp);
    }
    if (!m_options.stencil.isEmpty()) { // §5: a stencil over the whole viewport
        StencilController* stencil = m_window->stencil();
        if (!stencil->choose(m_options.stencil)) {
            fail(QStringLiteral("there is no stencil called %1").arg(m_options.stencil));
            return;
        }
        stencil->setTile(true);
        stencil->setVisible(true);
    }
    // Strokes along the front half of the ring (facing the camera, which looks along -Z
    // from +Z): each starts at another angle.
    for (int s = 0; s < m_options.strokes; ++s) {
        m_ringAngles.push_back(
            0.3f + 2.5f * static_cast<float>(s) / static_cast<float>(std::max(1, m_options.strokes)) -
            kStrokeArc * 0.5f);
    }
    spdlog::info(
        "Stroke benchmark: level {} of a {}-quad torus, {} faces, built in {:.1f} s; brush {:.1f} px", level,
        m_baseQuads, mesh.active().faceCount(), m_buildSeconds, m_brushPixels);
    m_stage = Stage::WarmingUp;
    m_frame = 0;
    viewport->requestUpdate();
}

// One pen sample of the current stroke, through Qt's input path.
void StrokeBenchmark::tick() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    const float t = static_cast<float>(m_sample) / static_cast<float>(kSamplesPerStroke - 1);
    const float angle = m_ringAngles[static_cast<std::size_t>(m_stroke)] + kStrokeArc * t;
    const QPointF at = pixelOf(viewport->camera(), ringTop(angle), viewport->size());
    const bool first = m_sample == 0;
    const bool last = m_sample == kSamplesPerStroke - 1;
    const QEvent::Type type = first  ? QEvent::MouseButtonPress
                              : last ? QEvent::MouseButtonRelease
                                     : QEvent::MouseMove;
    const Qt::MouseButtons state = last ? Qt::NoButton : Qt::LeftButton;
    const Qt::MouseButton changed = first || last ? Qt::LeftButton : Qt::NoButton;
    qt_handleMouseEvent(viewport, at, viewport->mapToGlobal(at), state, changed, type, Qt::NoModifier,
                        m_timestamp);
    m_timestamp += 1000 / kSampleRateHz;
    ++m_samplesSent;
    if (!last) {
        ++m_sample;
        return;
    }
    m_sample = 0;
    if (++m_stroke == m_options.strokes) {
        m_pen.stop();
        QTimer::singleShot(0, this, &StrokeBenchmark::strokesDone);
    }
}

void StrokeBenchmark::strokesDone() {
    VulkanViewport* viewport = m_window->viewport();
    m_window->strokes()->waitForStrokes();
    viewport->finishRenderJobs();
    m_strokingSeconds = std::chrono::duration<double>(Clock::now() - m_strokingStarted).count();
    if (const auto memory = platform::processMemory()) {
        m_faultsAfter = memory->pageFaults;
        m_residentAfter = memory->residentBytes;
    }
    m_latencies = viewport->takePatchLatencies();
    m_uploads = viewport->takePatchUploadTimes();
    m_renderWaits = viewport->takePatchQueueTimes();
    m_compute = viewport->takePatchComputeTimes();
    m_stages = viewport->takeFrameStages();
    const std::size_t recorded = m_window->levels()->history().count();
    if (recorded != static_cast<std::size_t>(m_options.strokes)) {
        fail(
            QStringLiteral("%1 strokes drawn but %2 recorded for undo").arg(m_options.strokes).arg(recorded));
        return;
    }
    m_stage = Stage::Undoing;
    undoNext();
}

// Undoes one stroke per call (each an undo job); then compares.
void StrokeBenchmark::undoNext() {
    if (m_finished || m_stage != Stage::Undoing || m_window->levels()->busy()) {
        return;
    }
    if (m_window->levels()->canUndo()) {
        ++m_undone;
        m_window->levels()->undo();
        return;
    }
    m_stage = Stage::Done;
    report();
}

void StrokeBenchmark::report() {
    const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
    const std::vector<Vec3>& positions = mesh.active().positions;
    const bool restored =
        positions.size() == m_startPositions.size() &&
        std::memcmp(positions.data(), m_startPositions.data(), positions.size() * sizeof(Vec3)) == 0;
    const Summary latency = summarize(m_latencies);
    const StrokeController::Totals& totals = m_window->strokes()->totals();
    const double hits = std::max<double>(1.0, static_cast<double>(totals.hits));
    const json::Value result = json::Object{
        {"benchmark", "cumadh --bench-stroke"},
        {"version", CUMADH_VERSION},
        {"mesh", json::Object{{"base", "torus of " + std::to_string(m_baseQuads) + " quads"},
                              {"level", static_cast<double>(m_level)},
                              {"faces", static_cast<double>(mesh.active().faceCount())},
                              {"buildSeconds", rounded(m_buildSeconds, 2)}}},
        {"strokes", json::Object{{"count", static_cast<double>(m_options.strokes)},
                                 {"samples", static_cast<double>(m_samplesSent)},
                                 {"sampleRateHz", static_cast<double>(kSampleRateHz)},
                                 {"brush", "Sculpt, radius 2 % of the bounding box diagonal"},
                                 {"stamp", m_options.stamp.toStdString()},
                                 {"stencil", m_options.stencil.toStdString()},
                                 {"brushPixels", rounded(m_brushPixels, 1)}}},
        {"worker",
         json::Object{
             {"batches", static_cast<double>(m_window->strokes()->totals().batches)},
             {"dabs", static_cast<double>(m_window->strokes()->totals().dabs)},
             {"dabMsPerBatch", rounded(m_window->strokes()->totals().dabMs /
                                       std::max<double>(1.0, double(m_window->strokes()->totals().batches)))},
             {"patchMsPerBatch",
              rounded(m_window->strokes()->totals().patchMs /
                      std::max<double>(1.0, double(m_window->strokes()->totals().batches)))},
             // What a patch carries against what the dabs move (TD-006: whole 4096-face
             // leaves at level 6 before leaves were split below a base face).
             {"verticesMovedPerEditingDab", rounded(static_cast<double>(totals.verticesMoved) / hits, 1)},
             {"verticesPatchedPerBatch",
              rounded(static_cast<double>(totals.patchedVertices) /
                          std::max<double>(1.0, double(m_window->strokes()->totals().batches)),
                      1)},
             {"dabMsPerDab", rounded(m_window->strokes()->totals().dabMs /
                                     std::max<double>(1.0, double(m_window->strokes()->totals().dabs)))},
             // Where dabMs goes (TD-009), per dab: waiting for the mesh lock, handling
             // samples (sampler and dabs), ending strokes (last dabs and undo records).
             {"msPerDab",
              json::Object{
                  {"lockWait", rounded(totals.lockWaitMs / std::max<double>(1.0, double(totals.dabs)), 4)},
                  {"samples", rounded(totals.samplesMs / std::max<double>(1.0, double(totals.dabs)), 4)},
                  {"finish", rounded(totals.finishMs / std::max<double>(1.0, double(totals.dabs)), 4)}}},
             {"finishMsPerStroke", rounded(totals.finishMs / std::max<double>(1.0, double(totals.strokes)))},
             // Per phase of an edit (folded in from the retired --bench-dab; StrokeStats).
             {"msPerEditingDab", json::Object{{"dabs", static_cast<double>(totals.hits)},
                                              {"find", rounded(totals.findMs / hits, 4)},
                                              {"brush", rounded(totals.brushMs / hits, 4)},
                                              {"write", rounded(totals.writeMs / hits, 4)}}}}},
        {"memory",
         json::Object{{"pageFaultsWhileStroking", static_cast<double>(m_faultsAfter - m_faultsBefore)},
                      {"strokingSeconds", rounded(m_strokingSeconds, 2)},
                      {"residentGbBefore", rounded(static_cast<double>(m_residentBefore) / 1e9, 2)},
                      {"residentGbAfter", rounded(static_cast<double>(m_residentAfter) / 1e9, 2)},
                      {"availableGbBefore", rounded(static_cast<double>(m_availableBefore) / 1e9, 2)}}},
        {"displayRefreshHz", rounded(m_refreshHz, 1)},
        {"screen", m_window->screen() != nullptr ? m_window->screen()->name().toStdString() : std::string()},
        {"viewportPixels", json::Array{static_cast<double>(m_window->viewport()->width()),
                                       static_cast<double>(m_window->viewport()->height())}},
        {"sampleToPatchMs", summaryJson(m_compute)},
        {"latencyMs", summaryJson(m_latencies)},
        {"uploadMs", summaryJson(m_uploads)},
        {"renderThreadWaitMs", summaryJson(m_renderWaits)},
        {"pacing", framePacingJson(*m_window->viewport(), m_stages)},
        {"budgetMs", kBudgetMs},
        {"tolerancePercent", 10},
        {"meetsBudgetAtP95", !m_latencies.empty() && latency.p95 <= kBudgetMs * kTolerance},
        {"undoneStrokes", static_cast<double>(m_undone)},
        {"undoRestoredBitExactly", restored},
        {"validationErrors", validationErrorCount()}};
    const std::string text = json::write(result);
    std::fputs(text.c_str(), stdout);
    std::fflush(stdout);
    spdlog::info("Stroke benchmark result:\n{}", text);
    if (!restored) {
        fail(QStringLiteral("undoing every stroke did not restore the level bit for bit"));
        return;
    }
    if (m_latencies.empty()) {
        fail(QStringLiteral("no patch reached the render thread"));
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    const SmokeResult exit = validationErrorCount() > 0 ? SmokeResult::ValidationErrors : SmokeResult::Pass;
    QCoreApplication::exit(static_cast<int>(exit));
}

void StrokeBenchmark::fail(const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_pen.stop();
    m_watchdog.stop();
    reportSmokeResult(SmokeResult::ImportFailed, QStringLiteral("FAIL, bench-stroke: ") + message);
    QCoreApplication::exit(static_cast<int>(SmokeResult::ImportFailed));
}

} // namespace cumadh::app
