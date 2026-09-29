#include "app/bench_render.h"

#include "app/main_window.h"
#include "app/qt_paths.h"
#include "app/smoke_test.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/json/json.h"
#include "core/math/stats.h"
#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"
#include "core/mesh/triangulate.h"
#include "core/scene/scene.h"
#include "gpu/device.h"
#include "io/import.h"
#include "render/offscreen_frames.h"

#include <QCoreApplication>
#include <QFileInfo>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

namespace cre::app {
namespace {

constexpr int kWarmupFrames = 30;
constexpr int kTimeoutMs = 900'000; // loading 20 M triangles from disk takes a while
constexpr double kTwoPi = 6.283185307179586;
constexpr double kTargetFps = 30.0; // PRD §5
constexpr int kUiProbeMs = 4;       // UI-thread timer period while measuring

double rounded(double value, int decimals = 2) {
    const double scale = std::pow(10.0, decimals);
    return std::round(value * scale) / scale;
}

double mebibytes(uint64_t bytes) { return rounded(static_cast<double>(bytes) / (1024.0 * 1024.0), 1); }

json::Value summaryJson(const std::vector<double>& ms) {
    const Summary s = summarize(ms);
    return json::Object{{"samples", static_cast<double>(s.count)},
                        {"mean", rounded(s.mean)},
                        {"p50", rounded(s.p50)},
                        {"p95", rounded(s.p95)},
                        {"min", rounded(s.min)},
                        {"max", rounded(s.max)}};
}

double fpsOf(const std::vector<double>& ms) {
    const Summary s = summarize(ms);
    return s.mean > 0.0 ? rounded(1000.0 / s.mean, 1) : 0.0;
}

} // namespace

RenderBenchmark::RenderBenchmark(MainWindow* window, const BenchOptions& options)
    : m_window(window), m_options(options) {
    m_uiProbe.setTimerType(Qt::PreciseTimer);
    m_uiProbe.setInterval(kUiProbeMs);
    connect(&m_uiProbe, &QTimer::timeout, this, &RenderBenchmark::onUiProbe);
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] { fail(QStringLiteral("timed out")); });
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &RenderBenchmark::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this,
            [this](const QString& message) { fail(QStringLiteral("renderer: ") + message); });
}

void RenderBenchmark::start() {
    m_watchdog.start(kTimeoutMs);
    m_clock.start();
    m_window->viewport()->requestUpdate();
}

void RenderBenchmark::onFramePresented() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    switch (m_stage) {
    case Stage::WaitingForRenderer:
        // Load once the renderer runs, so the upload is timed on its own.
        if (viewport->rendererRunning()) {
            m_stage = Stage::Done; // no re-entry while loading
            QTimer::singleShot(0, this, &RenderBenchmark::load);
        } else {
            viewport->requestUpdate();
        }
        return;
    case Stage::WarmingUp:
        if (++m_frame < kWarmupFrames) {
            viewport->requestUpdate();
            return;
        }
        m_stage = Stage::Measuring;
        m_frame = 0;
        m_startYaw = viewport->camera().yaw; // as framed after the upload
        if (!viewport->setFrameTiming(true)) {
            spdlog::warn("GPU timestamps unavailable; reporting CPU times only");
        }
        m_lastPresentNs = m_clock.nsecsElapsed();
        m_probeSink = &m_onScreenLatenessMs;
        m_lastProbeNs = m_lastPresentNs;
        m_uiProbe.start();
        orbit(m_frame);
        return;
    case Stage::Measuring: {
        const qint64 now = m_clock.nsecsElapsed();
        m_presentIntervalsMs.push_back(static_cast<double>(now - m_lastPresentNs) / 1.0e6);
        m_lastPresentNs = now;
        if (++m_frame >= m_options.frames) {
            m_stage = Stage::Done;
            QTimer::singleShot(0, this, &RenderBenchmark::finishOnScreen);
            return;
        }
        orbit(m_frame);
        return;
    }
    case Stage::Done: return;
    }
}

void RenderBenchmark::onUiProbe() {
    const qint64 now = m_clock.nsecsElapsed();
    if (m_probeSink != nullptr) {
        const double lateMs = static_cast<double>(now - m_lastProbeNs) / 1.0e6 - kUiProbeMs;
        m_probeSink->push_back(std::max(0.0, lateMs));
    }
    m_lastProbeNs = now;
}

void RenderBenchmark::orbit(int frame) {
    // One full turn around the model over the measured frames.
    VulkanViewport* viewport = m_window->viewport();
    viewport->camera().yaw = m_startYaw + static_cast<float>(kTwoPi * frame / std::max(1, m_options.frames));
    viewport->notifyCameraChanged(); // schedules the next frame
}

void RenderBenchmark::load() {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    auto scene = std::make_shared<Scene>();
    if (!m_options.meshPath.isEmpty()) {
        // A multi-object file is measured as it would be shown: one draw per object.
        io::SceneReadResult result = io::importScene(toPath(m_options.meshPath));
        if (!result.ok()) {
            fail(QStringLiteral("could not import %1: %2")
                     .arg(m_options.meshPath, QString::fromStdString(result.error)));
            return;
        }
        *scene = std::move(result.scene);
        m_source = QFileInfo(m_options.meshPath).fileName();
    } else {
        scene->objects.push_back(SceneObject{"torus", makeBenchmarkTorus(m_options.generateTriangles), true});
        m_source = QStringLiteral("generated torus");
    }
    const auto loaded = Clock::now();
    m_loadSeconds = std::chrono::duration<double>(loaded - start).count();

    QString error;
    if (!m_window->viewport()->setScene(std::move(scene), &error)) {
        fail(error);
        return;
    }
    m_uploadSeconds = std::chrono::duration<double>(Clock::now() - loaded).count();
    spdlog::info("Benchmark mesh loaded in {:.2f} s, uploaded in {:.2f} s", m_loadSeconds, m_uploadSeconds);

    render::DisplayOptions options = m_window->viewport()->displayOptions();
    options.wireframe = false; // PRD M1: matcap mode
    m_window->viewport()->setDisplayOptions(options);
    m_stage = Stage::WarmingUp;
    m_frame = 0;
    m_window->viewport()->requestUpdate();
}

// What the off-screen phase measures on the render thread, read on the UI thread once
// the job has finished.
struct OffscreenRun {
    bool ok = false;
    std::string error;
    render::OffscreenTimes times;
    std::string deviceName;
    uint64_t meshBytes = 0;
    uint64_t allocatedBytes = 0;
    VkExtent2D extent{};
    int samples = 1;
};

void RenderBenchmark::finishOnScreen() {
    VulkanViewport* viewport = m_window->viewport();
    std::vector<double> onScreenGpu = viewport->takeGpuFrameTimes();
    viewport->setFrameTiming(false);
    m_probeSink = &m_offScreenLatenessMs;

    // Off screen: the same orbit, not tied to the display's refresh. It runs on the
    // render thread while the UI thread keeps handling events (and the probe ticks).
    const Camera camera = viewport->camera();
    const render::DisplayOptions options = viewport->displayOptions();
    const float startYaw = m_startYaw;
    const int frames = m_options.frames;
    auto run = std::make_shared<OffscreenRun>();
    viewport->postToRenderThread(
        [run, camera, options, startYaw, frames](RenderContext* context) {
            if (context == nullptr) {
                run->error = "the renderer is not running";
                return;
            }
            run->ok = render::renderOffscreenFrames(
                context->device, context->renderer, frames,
                [&camera, startYaw, frames](int frame) {
                    Camera c = camera;
                    c.yaw = startYaw + static_cast<float>(kTwoPi * frame / std::max(1, frames));
                    return c;
                },
                options, run->times, run->error);
            for (const std::unique_ptr<render::GpuMesh>& gpuMesh : context->renderer.meshes()) {
                run->meshBytes += gpuMesh->positions.size() + gpuMesh->normals.size() +
                                  gpuMesh->triangles.size() + gpuMesh->edges.size();
            }
            run->deviceName = context->device.properties().deviceName;
            run->allocatedBytes = context->device.allocatedDeviceLocalBytes();
            run->extent = context->renderer.extent();
            run->samples = static_cast<int>(context->renderer.sampleCount());
        },
        [this, run, onScreenGpu = std::move(onScreenGpu)] { report(*run, onScreenGpu); });
}

void RenderBenchmark::report(const OffscreenRun& run, const std::vector<double>& onScreenGpu) {
    onUiProbe(); // a tick now, in case the UI thread was held up until the end
    m_uiProbe.stop();
    m_probeSink = nullptr;
    if (!run.ok) {
        fail(QString::fromStdString(run.error));
        return;
    }

    uint64_t vertices = 0;
    uint64_t faces = 0;
    uint64_t triangles = 0;
    for (const SceneObject& object : m_window->viewport()->scene()->objects) {
        vertices += object.mesh.active().vertexCount();
        faces += object.mesh.active().faceCount();
        triangles += triangleCount(object.mesh.active());
    }
    const render::OffscreenTimes& offscreen = run.times;
    const double onScreenFps = fpsOf(m_presentIntervalsMs);
    const double offscreenFps = fpsOf(offscreen.cpuMs);
    const double gpuFps = fpsOf(offscreen.gpuMs.empty() ? onScreenGpu : offscreen.gpuMs);

    const json::Value report = json::Object{
        {"benchmark", "cre --bench-render"},
        {"version", CRE_VERSION},
        {"device", run.deviceName},
        {"mesh", json::Object{{"source", m_source.toStdString()},
                              {"objects", static_cast<double>(m_window->viewport()->scene()->objects.size())},
                              {"vertices", static_cast<double>(vertices)},
                              {"faces", static_cast<double>(faces)},
                              {"triangles", static_cast<double>(triangles)},
                              {"loadSeconds", rounded(m_loadSeconds)},
                              {"uploadSeconds", rounded(m_uploadSeconds)}}},
        {"gpuMemoryMiB", json::Object{{"meshBuffers", mebibytes(run.meshBytes)},
                                      {"allocatedByCre", mebibytes(run.allocatedBytes)}}},
        {"viewport", json::Object{{"width", static_cast<double>(run.extent.width)},
                                  {"height", static_cast<double>(run.extent.height)},
                                  {"msaaSamples", static_cast<double>(run.samples)},
                                  {"display", "matcap, grid and ground plane, no wireframe"}}},
        {"onScreen", json::Object{{"presentMode", "FIFO (vsync), render thread"},
                                  {"frames", static_cast<double>(m_presentIntervalsMs.size())},
                                  {"presentToPresentMs", summaryJson(m_presentIntervalsMs)},
                                  {"gpuFrameMs", summaryJson(onScreenGpu)},
                                  {"fps", onScreenFps}}},
        {"offScreen", json::Object{{"presentMode", "none (no vsync), one frame at a time"},
                                   {"frames", static_cast<double>(offscreen.cpuMs.size())},
                                   {"cpuFrameMs", summaryJson(offscreen.cpuMs)},
                                   {"gpuFrameMs", summaryJson(offscreen.gpuMs)},
                                   {"fps", offscreenFps}}},
        {"uiTimerLatenessMs", json::Object{{"timerPeriodMs", static_cast<double>(kUiProbeMs)},
                                           {"onScreen", summaryJson(m_onScreenLatenessMs)},
                                           {"offScreen", summaryJson(m_offScreenLatenessMs)}}},
        {"gpuLimitedFps", gpuFps},
        {"targetFps", kTargetFps},
        {"meetsTarget", offscreenFps >= kTargetFps || onScreenFps >= kTargetFps},
        {"validationErrors", validationErrorCount()}};
    const std::string text = json::write(report);
    std::fputs(text.c_str(), stdout);
    std::fflush(stdout);
    spdlog::info("Benchmark result:\n{}", text);

    m_finished = true;
    m_watchdog.stop();
    const SmokeResult result = validationErrorCount() > 0 ? SmokeResult::ValidationErrors : SmokeResult::Pass;
    QCoreApplication::exit(static_cast<int>(result));
}

void RenderBenchmark::fail(const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    reportSmokeResult(SmokeResult::ImportFailed, QStringLiteral("FAIL, bench-render: ") + message);
    QCoreApplication::exit(static_cast<int>(SmokeResult::ImportFailed));
}

} // namespace cre::app
