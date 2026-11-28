#include "app/bench_paint.h"

#include "app/bench_pacing.h"
#include "app/bench_pen.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/paint_controller.h"
#include "app/smoke_test.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/json/json.h"
#include "core/math/stats.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "paint/channel_stack.h"

#include <QCoreApplication>
#include <QDockWidget>
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>

// Qt's own input entry point for synthetic mouse events (LESSON-TEST-002).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kWarmupFrames = 10;
constexpr int kTimeoutMs = 900'000;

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

// cumadh_paint_bench's plane: n x n quads over [0, 1]^2, gently wavy, its quadrants four UV
// islands 0.48 wide with 0.01 margins in tile 1001.
Mesh benchPlane(uint32_t n) {
    Mesh mesh;
    mesh.positions.reserve(static_cast<std::size_t>(n + 1) * (n + 1));
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = static_cast<float>(i) / static_cast<float>(n);
            const float y = static_cast<float>(j) / static_cast<float>(n);
            mesh.positions.push_back({x, y, 0.01f * std::sin(12.0f * x) * std::cos(9.0f * y)});
        }
    }
    mesh.faces.reserve(static_cast<std::size_t>(n) * n);
    mesh.corners.reserve(static_cast<std::size_t>(n) * n * 4);
    mesh.uvs.reserve(static_cast<std::size_t>(n) * n * 4);
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t corners[4] = {j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1,
                                         (j + 1) * (n + 1) + i};
            mesh.addFace(corners);
            const float qx = i < n / 2 ? 0.0f : 0.5f;
            const float qy = j < n / 2 ? 0.0f : 0.5f;
            for (const uint32_t v : corners) {
                const Vec3 p = mesh.positions[v];
                mesh.uvs.push_back({qx + 0.01f + (p.x - qx) * 0.96f, qy + 0.01f + (p.y - qy) * 0.96f});
            }
        }
    }
    return mesh;
}

// The worker's totals at the end of the warm-up stroke, subtracted from the final ones.
StrokeController::Totals since(const StrokeController::Totals& now, const StrokeController::Totals& then) {
    StrokeController::Totals d = now;
    d.strokes -= then.strokes;
    d.batches -= then.batches;
    d.dabs -= then.dabs;
    d.hits -= then.hits;
    d.dabMs -= then.dabMs;
    d.patchMs -= then.patchMs;
    d.verticesMoved -= then.verticesMoved;
    d.findMs -= then.findMs;
    d.brushMs -= then.brushMs;
    d.writeMs -= then.writeMs;
    d.lockWaitMs -= then.lockWaitMs;
    d.samplesMs -= then.samplesMs;
    d.finishMs -= then.finishMs;
    return d;
}

} // namespace

PaintBenchmark::PaintBenchmark(MainWindow* window, const PaintBenchOptions& options)
    : m_window(window), m_options(options) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] { fail(QStringLiteral("timed out")); });
    connect(&m_pen, &BenchPenClock::tick, this, &PaintBenchmark::tick);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &PaintBenchmark::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this,
            [this](const QString& message) { fail(QStringLiteral("renderer: ") + message); });
    connect(m_window->levels(), &LevelController::busyChanged, this, [this](bool busy) {
        if (!busy && m_stage == Stage::Undoing) {
            QTimer::singleShot(0, this, &PaintBenchmark::undoNext);
        }
    });
}

void PaintBenchmark::start() {
    m_watchdog.start(kTimeoutMs);
    // The brush's 50 px are a share of the viewport's height: measure in a viewport near
    // cumadh_paint_bench's 1920 x 1080 (the window maximised, no panels), where a dab reaches
    // about as many texels as there.
    for (QDockWidget* dock : m_window->findChildren<QDockWidget*>()) {
        dock->hide();
    }
    // Pacing follows the screen's rate: the fastest screen, or the one --bench-screen names.
    QScreen* target = benchScreen(m_options.screen);
    if (target == nullptr) {
        // From the event loop: start() runs before it, where exit() would be lost.
        const QString message = QStringLiteral("no screen matches --bench-screen %1 (screens: %2)")
                                    .arg(m_options.screen, screenList());
        QTimer::singleShot(0, this, [this, message] { fail(message); });
        return;
    }
    if (target != m_window->screen()) {
        m_window->move(target->availableGeometry().topLeft() + QPoint(40, 40));
    }
    m_window->showMaximized();
    m_window->viewport()->requestUpdate();
}

void PaintBenchmark::onFramePresented() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    switch (m_stage) {
    case Stage::WaitingForRenderer:
        if (viewport->rendererRunning()) {
            m_stage = Stage::Done; // no re-entry while building
            QTimer::singleShot(0, this, &PaintBenchmark::load);
        } else {
            viewport->requestUpdate();
        }
        return;
    case Stage::WarmingUp:
        if (++m_frame < kWarmupFrames || m_window->materials()->loading()) {
            viewport->requestUpdate();
            return;
        }
        m_refreshHz = m_window->screen() != nullptr ? m_window->screen()->refreshRate() : 0.0;
        m_stage = Stage::Stroking;
        m_pen.start(std::chrono::microseconds(1'000'000 / kSampleRateHz));
        return;
    default: return;
    }
}

void PaintBenchmark::load() {
    const auto started = Clock::now();
    const auto n =
        static_cast<uint32_t>(std::max(2.0, std::ceil(std::sqrt(static_cast<double>(m_options.faces)))));
    m_quads = n * n;
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"plane", MultiresMesh(benchPlane(n)), true});
    m_buildSeconds = std::chrono::duration<double>(Clock::now() - started).count();
    VulkanViewport* viewport = m_window->viewport();
    QString error;
    if (!viewport->setScene(scene, &error)) {
        fail(error);
        return;
    }
    render::DisplayOptions options = viewport->displayOptions();
    options.wireframe = false;
    options.grid = false;
    options.groundPlane = false;
    viewport->setDisplayOptions(options);
    viewport->camera().yaw = 0.0f;
    viewport->camera().pitch = 0.0f;
    viewport->frameAll();

    const auto setUp = Clock::now();
    PaintController* paint = m_window->paint();
    paint->setBrush(paint::PaintBrushKind::Paint); // paint mode (and lit shading) on
    paint->setChannel(paint::PaintChannel::Diffuse);
    if (!paint->setupChannel(m_options.side, paint::defaultFormat(paint::PaintChannel::Diffuse), &error)) {
        fail(error);
        return;
    }
    paint->setSize(kBrushPixels);
    if (m_options.spacing > 0.0f) {
        paint->currentPreset().spacing = m_options.spacing;
    }
    paint->setColour({0.8f, 0.2f, 0.1f});
    for (QDockWidget* dock : m_window->findChildren<QDockWidget*>()) {
        dock->hide(); // paint mode opened the material panels
    }
    // As cumadh_paint_bench: the plane fills the viewport's height, looked at square on.
    Camera& camera = viewport->camera();
    camera.focus = {0.5f, 0.5f, 0.0f};
    camera.pivot = camera.focus;
    camera.distance = 1.0f / (2.0f * std::tan(camera.fieldOfViewY * 0.5f));
    viewport->notifyCameraChanged();
    m_setupSeconds = std::chrono::duration<double>(Clock::now() - setUp).count();
    spdlog::info("Paint benchmark: {} quads, {} x {} Diffuse channel, brush {} px", m_quads, m_options.side,
                 m_options.side, kBrushPixels);
    m_stage = Stage::WarmingUp;
    m_frame = 0;
    viewport->requestUpdate();
}

// One pen sample of the current stroke, through Qt's input path.
void PaintBenchmark::tick() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    // A loop around the viewport's centre, a different one per stroke, 10 px a sample.
    const float w = static_cast<float>(viewport->width());
    const float h = static_cast<float>(viewport->height());
    const float radius = 0.3f * std::min(w, h);
    const int index = m_stroke + 1;
    const QPointF centre(w * (0.45f + 0.02f * static_cast<float>(index % 5)),
                         h * (0.45f + 0.02f * static_cast<float>(index % 3)));
    const float angle =
        static_cast<float>(m_sample) * m_options.pixelsPerSample / radius + 0.7f * static_cast<float>(index);
    const QPointF at = centre + QPointF(radius * std::cos(angle), 0.7f * radius * std::sin(angle));
    const bool first = m_sample == 0;
    const bool last = m_sample == kSamplesPerStroke - 1;
    const QEvent::Type type = first  ? QEvent::MouseButtonPress
                              : last ? QEvent::MouseButtonRelease
                                     : QEvent::MouseMove;
    qt_handleMouseEvent(viewport, at, viewport->mapToGlobal(at), last ? Qt::NoButton : Qt::LeftButton,
                        first || last ? Qt::LeftButton : Qt::NoButton, type, Qt::NoModifier, m_timestamp);
    m_timestamp += 1000 / kSampleRateHz;
    if (!last) {
        ++m_sample;
        return;
    }
    m_sample = 0;
    if (m_stroke < 0) {
        // The warm-up stroke built the coverage map: measure from here.
        m_pen.stop();
        m_window->strokes()->waitForStrokes();
        viewport->finishRenderJobs();
        m_afterWarmup = m_window->strokes()->totals();
        viewport->takePatchLatencies();
        viewport->takePatchUploadTimes();
        viewport->takePatchQueueTimes();
        viewport->takePatchComputeTimes();
        viewport->takeFrameStages();
        viewport->takePaintGpuTimes();
        m_stroke = 0;
        m_pen.start(std::chrono::microseconds(1'000'000 / kSampleRateHz));
        return;
    }
    if (++m_stroke == m_options.strokes) {
        m_pen.stop();
        QTimer::singleShot(0, this, &PaintBenchmark::strokesDone);
    }
}

void PaintBenchmark::strokesDone() {
    VulkanViewport* viewport = m_window->viewport();
    m_window->strokes()->waitForStrokes();
    viewport->finishRenderJobs();
    viewport->requestUpdate();
    QTimer::singleShot(100, this, [this, viewport] { // a frame records the last patches
        viewport->finishRenderJobs();
        m_latencies = viewport->takePatchLatencies();
        m_uploads = viewport->takePatchUploadTimes();
        m_compute = viewport->takePatchComputeTimes();
        m_stages = viewport->takeFrameStages();
        m_gpuTimes = viewport->takePaintGpuTimes();
        m_stage = Stage::Undoing;
        undoNext();
    });
}

void PaintBenchmark::undoNext() {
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

void PaintBenchmark::report() {
    const paint::ChannelStack* stack = m_window->paint()->stack();
    const bool restored = stack != nullptr && !stack->layers().empty() &&
                          stack->layers().front().texels.keys().empty() && stack->composite().keys().empty();
    const StrokeController::Totals t = since(m_window->strokes()->totals(), m_afterWarmup);
    const double batches = std::max<double>(1.0, static_cast<double>(t.batches));
    const double hits = std::max<double>(1.0, static_cast<double>(t.hits));
    const Summary latency = summarize(m_latencies);
    // GPU time of the paint jobs (ADR-023): per job, and per dab over all jobs.
    std::vector<double> jobMs;
    double gpuMs = 0.0;
    double gpuDabs = 0.0;
    for (const render::PaintEngine::Timing& timing : m_gpuTimes) {
        jobMs.push_back(timing.ms);
        gpuMs += timing.ms;
        gpuDabs += static_cast<double>(timing.dabs);
    }
    const json::Value result = json::Object{
        {"benchmark", "cumadh --bench-paint"},
        {"version", CUMADH_VERSION},
        {"mesh", json::Object{{"quads", static_cast<double>(m_quads)},
                              {"buildSeconds", rounded(m_buildSeconds, 2)},
                              {"channelSetUpSeconds", rounded(m_setupSeconds, 2)}}},
        {"channel", json::Object{{"name", "diffuse"}, {"side", static_cast<double>(m_options.side)}}},
        {"paintPath", m_window->paint()->gpuPainting() ? "gpu" : "cpu"},
        // Strokes that went on on the CPU, and GPU jobs refused (M4 review B2: on a GPU whose
        // pool limit was its whole budget nearly every job was refused).
        {"fallbacks", static_cast<double>(m_window->paint()->fallbacks())},
        {"refusedJobs", static_cast<double>(m_window->viewport()->paintJobsRefused())},
        {"gpu",
         json::Object{{"device", std::string(m_window->viewport()->physicalDeviceProperties()->deviceName)},
                      {"jobMs", summaryJson(jobMs)},
                      {"msPerDab", rounded(gpuDabs > 0.0 ? gpuMs / gpuDabs : 0.0, 4)}}},
        {"strokes", json::Object{{"count", static_cast<double>(m_options.strokes)},
                                 {"samplesPerStroke", static_cast<double>(kSamplesPerStroke)},
                                 {"sampleRateHz", static_cast<double>(kSampleRateHz)},
                                 {"pixelsPerSample", static_cast<double>(m_options.pixelsPerSample)},
                                 {"spacing", static_cast<double>(m_window->paint()->currentPreset().spacing)},
                                 {"brush", "Paint Brush"},
                                 {"brushPixels", static_cast<double>(kBrushPixels)}}},
        {"worker",
         json::Object{{"batches", static_cast<double>(t.batches)},
                      {"dabs", static_cast<double>(t.dabs)},
                      {"dabsThatPainted", static_cast<double>(t.hits)},
                      {"texelsPerPaintingDab", rounded(static_cast<double>(t.verticesMoved) / hits, 0)},
                      {"msPerBatch", json::Object{{"samples", rounded(t.samplesMs / batches)},
                                                  {"flushToGpu", rounded(t.patchMs / batches)},
                                                  {"total", rounded((t.dabMs + t.patchMs) / batches)}}},
                      {"msPerPaintingDab", json::Object{{"find", rounded(t.findMs / hits)},
                                                        {"paint", rounded(t.brushMs / hits)}}},
                      {"flushMsPerBatch", rounded(t.writeMs / batches)},
                      {"penUpMsPerStroke", rounded(t.finishMs / std::max<double>(1.0, double(t.strokes)))}}},
        {"displayRefreshHz", rounded(m_refreshHz, 1)},
        {"screen", m_window->screen() != nullptr ? m_window->screen()->name().toStdString() : std::string()},
        {"viewportPixels", json::Array{static_cast<double>(m_window->viewport()->width()),
                                       static_cast<double>(m_window->viewport()->height())}},
        {"sampleToPatchMs", summaryJson(m_compute)},
        {"latencyMs", summaryJson(m_latencies)},
        {"recordMs", summaryJson(m_uploads)},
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
    spdlog::info("Paint benchmark result:\n{}", text);
    if (!restored) {
        fail(QStringLiteral("undoing every stroke did not leave the layer empty"));
        return;
    }
    if (m_latencies.empty()) {
        fail(QStringLiteral("no paint reached the render thread"));
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    const SmokeResult exit = validationErrorCount() > 0 ? SmokeResult::ValidationErrors : SmokeResult::Pass;
    QCoreApplication::exit(static_cast<int>(exit));
}

void PaintBenchmark::fail(const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_pen.stop();
    m_watchdog.stop();
    reportSmokeResult(SmokeResult::ImportFailed, QStringLiteral("FAIL, bench-paint: ") + message);
    QCoreApplication::exit(static_cast<int>(SmokeResult::ImportFailed));
}

} // namespace cumadh::app
