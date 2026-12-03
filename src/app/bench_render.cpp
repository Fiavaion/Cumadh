#include "app/bench_render.h"

#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/qt_paths.h"
#include "app/smoke_test.h"
#include "app/view_modes_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/image/image.h"
#include "core/image/udim.h"
#include "core/json/json.h"
#include "core/math/stats.h"
#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"
#include "core/mesh/triangulate.h"
#include "core/scene/scene.h"
#include "gpu/device.h"
#include "io/import.h"
#include "render/offscreen_frames.h"
#include "render/pbr_pass.h"

#include <QCoreApplication>
#include <QDockWidget>
#include <QFileInfo>
#include <QLayout>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 30;
constexpr int kTimeoutMs = 900'000; // loading 20 M triangles from disk takes a while
constexpr double kTwoPi = 6.283185307179586;
constexpr double kTargetFps = 30.0; // PRD §5
// A timing target counts as met within 10 % of it (PRD §5, user decision 2026-11-27).
constexpr double kTolerance = 1.10; // on the frame time: 27.3 fps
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

// Per-corner UVs for the benchmark torus: u around the ring over two UDIM tiles (0..2),
// v around the tube; each face's corners unwrapped next to its first, so the seams where
// the angles wrap are real UV seams (extra display vertices).
void addTorusUvs(Mesh& torus) {
    constexpr double kPi = 3.141592653589793;
    std::vector<Vec2> vertexUv(torus.positions.size());
    for (std::size_t v = 0; v < torus.positions.size(); ++v) {
        const Vec3 p = torus.positions[v];
        const double ring = std::atan2(static_cast<double>(p.z), static_cast<double>(p.x));
        const double centreX = std::cos(ring);
        const double centreZ = std::sin(ring);
        const double outward = p.x * centreX + p.z * centreZ - 1.0; // ring radius 1
        const double tube = std::atan2(static_cast<double>(p.y), outward);
        vertexUv[v] = {static_cast<float>((ring / (2.0 * kPi) + 0.5) * 2.0),
                       static_cast<float>(tube / (2.0 * kPi) + 0.5)};
    }
    torus.uvs.clear();
    torus.uvs.reserve(torus.corners.size());
    for (const Face& face : torus.faces) {
        const Vec2 first = vertexUv[torus.corners[face.firstCorner]];
        for (uint32_t i = 0; i < face.cornerCount; ++i) {
            Vec2 uv = vertexUv[torus.corners[face.firstCorner + i]];
            uv.x += uv.x - first.x > 1.0f ? -2.0f : first.x - uv.x > 1.0f ? 2.0f : 0.0f;
            uv.y += uv.y - first.y > 0.5f ? -1.0f : first.y - uv.y > 0.5f ? 1.0f : 0.0f;
            torus.uvs.push_back(uv);
        }
    }
}

// A 2048 x 2048 test texture: a checker (diffuse, sRGB) or gentle bumps (normal map).
std::shared_ptr<const Image> benchTexture(bool normalMap, int tile) {
    constexpr int kSize = 2048;
    std::string error;
    std::optional<Image> image = Image::create(kSize, kSize, 3, PixelType::UInt8, error,
                                               normalMap ? ColorSpace::Linear : ColorSpace::Srgb);
    if (!image) {
        return nullptr;
    }
    std::vector<uint8_t>& texels = *image->uint8Samples();
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            uint8_t* t = &texels[(static_cast<std::size_t>(y) * kSize + x) * 3];
            if (normalMap) {
                const float nx = 0.3f * std::sin(x * 0.05f);
                const float ny = 0.3f * std::sin(y * 0.05f);
                const float nz = std::sqrt(std::max(0.0f, 1.0f - nx * nx - ny * ny));
                t[0] = static_cast<uint8_t>(std::lround((nx * 0.5f + 0.5f) * 255.0f));
                t[1] = static_cast<uint8_t>(std::lround((ny * 0.5f + 0.5f) * 255.0f));
                t[2] = static_cast<uint8_t>(std::lround((nz * 0.5f + 0.5f) * 255.0f));
            } else {
                const bool dark = ((x / 128) + (y / 128) + tile) % 2 == 0;
                t[0] = dark ? 90 : 220;
                t[1] = dark ? 60 : 180;
                t[2] = dark ? 40 : 150;
            }
        }
    }
    return std::make_shared<const Image>(std::move(*image));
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
    if (m_options.viewport.isValid()) { // the panels hidden, the viewport at the asked size
        for (QDockWidget* dock : m_window->findChildren<QDockWidget*>()) {
            dock->hide();
        }
        m_window->layout()->activate();
        m_window->resize(m_window->size() + m_options.viewport - m_window->centralWidget()->size());
    }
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
        // The lit mode measures with its environment in place (prepared on a worker).
        if (m_window->lighting()->environmentBusy() || ++m_frame < kWarmupFrames) {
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
        Mesh torus = makeBenchmarkTorus(m_options.generateTriangles);
        if (m_options.textured) {
            addTorusUvs(torus);
        }
        scene->objects.push_back(SceneObject{"torus", MultiresMesh(std::move(torus)), true});
        m_source = m_options.textured ? QStringLiteral("generated torus with UVs")
                                      : QStringLiteral("generated torus");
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
    options.wireframe = false; // PRD M1: matcap mode (lit with --bench-shading lit)
    m_window->viewport()->setDisplayOptions(options);
    if (m_options.lit || m_options.flat) {
        m_window->lighting()->setShading(m_options.lit ? render::ShadingMode::Lit
                                                       : render::ShadingMode::Flat);
    }
    if (m_options.ambientOcclusion || m_options.cavity) {
        render::ViewportFilters filters = m_window->viewModes()->filters();
        filters.ambientOcclusion = m_options.ambientOcclusion;
        filters.cavity = m_options.cavity;
        m_window->viewModes()->setFilters(filters);
    }
    if (m_options.textured) {
        auto binding = std::make_shared<render::MaterialBinding>();
        binding->material.channel(MaterialChannel::Specular).value = {0.04f, 0.04f, 0.04f};
        for (int tile = 0; tile < 2; ++tile) {
            binding->textures[static_cast<std::size_t>(MaterialChannel::Diffuse)].push_back(
                {kFirstUdim + tile, benchTexture(false, tile)});
            binding->textures[static_cast<std::size_t>(MaterialChannel::Normal)].push_back(
                {kFirstUdim + tile, benchTexture(true, tile)});
        }
        m_window->viewport()->setMaterial(0, std::move(binding));
    }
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
        {"benchmark", "cumadh --bench-render"},
        {"version", CUMADH_VERSION},
        {"device", run.deviceName},
        {"mesh", json::Object{{"source", m_source.toStdString()},
                              {"objects", static_cast<double>(m_window->viewport()->scene()->objects.size())},
                              {"vertices", static_cast<double>(vertices)},
                              {"faces", static_cast<double>(faces)},
                              {"triangles", static_cast<double>(triangles)},
                              {"loadSeconds", rounded(m_loadSeconds)},
                              {"uploadSeconds", rounded(m_uploadSeconds)}}},
        {"gpuMemoryMiB", json::Object{{"meshBuffers", mebibytes(run.meshBytes)},
                                      {"allocatedByCumadh", mebibytes(run.allocatedBytes)}}},
        {"viewport", json::Object{{"width", static_cast<double>(run.extent.width)},
                                  {"height", static_cast<double>(run.extent.height)},
                                  {"msaaSamples", static_cast<double>(run.samples)},
                                  {"display", displayText().toStdString()},
                                  {"textured", m_options.textured}}},
        {"onScreen", json::Object{{"presentMode", m_window->viewport()->presentMode() + ", render thread"},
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
        {"tolerancePercent", 10},
        {"meetsTarget", offscreenFps * kTolerance >= kTargetFps || onScreenFps * kTolerance >= kTargetFps},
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

QString RenderBenchmark::displayText() const {
    QString text = m_options.lit    ? QStringLiteral("lit (PBR)")
                   : m_options.flat ? QStringLiteral("flat")
                                    : QStringLiteral("matcap");
    text += QStringLiteral(", grid and ground plane, no wireframe");
    if (m_options.ambientOcclusion) {
        text += QStringLiteral(", ambient occlusion");
    }
    if (m_options.cavity) {
        text += QStringLiteral(", cavity");
    }
    return text;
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

} // namespace cumadh::app
