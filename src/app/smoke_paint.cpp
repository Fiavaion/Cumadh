#include "app/smoke_paint.h"

#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/material_dock.h"
#include "app/paint_controller.h"
#include "app/paint_stroke_job.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/image/udim.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "paint/channel_stack.h"
#include "render/texture_data.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QWindow>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>

// Qt's own input entry point for synthetic mouse events (LESSON-TEST-002).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 300'000;
constexpr double kChangedAtLeast = 0.002; // 0.2 % of pixels differ: "the picture changed"
constexpr int kSide = 8192;               // PRD M4 "UV-based painting at 4 k / 8 k"
constexpr int kQuads = 32;
// Blocks of tile 1001 the checks read back: on the red stroke (v 0.52), and where the
// green stroke (u 0.5) crosses it.
constexpr int kRedBlock[2] = {static_cast<int>(0.35 * kSide) / 64,
                              static_cast<int>((1.0 - 0.52) * kSide) / 64};
constexpr int kCrossBlock[2] = {static_cast<int>(0.5 * kSide) / 64,
                                static_cast<int>((1.0 - 0.52) * kSide) / 64};

double changedFraction(const std::vector<render::Rgb8>& a, const std::vector<render::Rgb8>& b) {
    if (a.size() != b.size() || a.empty()) {
        return 1.0;
    }
    std::size_t changed = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        changed += a[i] == b[i] ? 0 : 1;
    }
    return static_cast<double>(changed) / static_cast<double>(a.size());
}

// A plane of kQuads x kQuads quads over [0, 1]^2 at z = 0 facing +z, UV (x, y): tile 1001.
Mesh uvPlane() {
    Mesh mesh;
    for (int j = 0; j <= kQuads; ++j) {
        for (int i = 0; i <= kQuads; ++i) {
            mesh.positions.push_back({static_cast<float>(i) / kQuads, static_cast<float>(j) / kQuads, 0.0f});
        }
    }
    const auto at = [](int i, int j) { return static_cast<uint32_t>(j * (kQuads + 1) + i); };
    for (int j = 0; j < kQuads; ++j) {
        for (int i = 0; i < kQuads; ++i) {
            const uint32_t quad[4] = {at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)};
            mesh.addFace(quad);
            for (const uint32_t v : quad) {
                mesh.uvs.push_back({mesh.positions[v].x, mesh.positions[v].y});
            }
        }
    }
    return mesh;
}

} // namespace

PaintSmokeTest::PaintSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(20);
    connect(&m_poll, &QTimer::timeout, this, &PaintSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &PaintSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
}

void PaintSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->viewport()->requestUpdate();
}

bool PaintSmokeTest::load() {
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"plane", MultiresMesh(uvPlane()), true});
    QString error;
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->setScene(scene, &error)) {
        m_log << error;
        return false;
    }
    render::DisplayOptions options = viewport->displayOptions();
    options.wireframe = false;
    options.grid = false;
    options.groundPlane = false;
    viewport->setDisplayOptions(options);
    viewport->camera().yaw = 0.0f;
    viewport->camera().pitch = 0.0f;
    viewport->frameAll();
    return true;
}

QString PaintSmokeTest::idle() const {
    // The default environment is prefiltered on a thread (5 s on a software Vulkan): a frame
    // kept before it arrived differs from every frame after it (CI, Linux, 2026-11-26).
    return m_window->levels()->busy() || m_window->strokes()->strokeInProgress() ||
                   m_window->materials()->loading() || m_window->lighting()->environmentBusy()
               ? QStringLiteral("wait")
               : QString();
}

QPointF PaintSmokeTest::pixelOf(float x, float y) const {
    const VulkanViewport* viewport = m_window->viewport();
    const Camera& camera = viewport->camera();
    const Vec3 d = Vec3{x, y, 0.0f} - camera.eye();
    const float depth = dot(d, camera.forward());
    const float tanHalf = std::tan(camera.fieldOfViewY * 0.5f);
    const float aspect =
        static_cast<float>(viewport->width()) / static_cast<float>(std::max(viewport->height(), 1));
    const float ndcX = dot(d, camera.right()) / (depth * tanHalf * aspect);
    const float ndcY = dot(d, camera.up()) / (depth * tanHalf);
    return {(ndcX + 1.0f) * 0.5f * viewport->width(), (1.0f - ndcY) * 0.5f * viewport->height()};
}

void PaintSmokeTest::stroke(QPointF from, QPointF to, bool release) {
    VulkanViewport* viewport = m_window->viewport();
    constexpr int kSamples = 40;
    for (int i = 0; i < kSamples; ++i) {
        const double t = static_cast<double>(i) / (kSamples - 1);
        const QPointF at = from + (to - from) * t;
        const bool first = i == 0;
        const bool last = release && i == kSamples - 1;
        const QEvent::Type type = first  ? QEvent::MouseButtonPress
                                  : last ? QEvent::MouseButtonRelease
                                         : QEvent::MouseMove;
        qt_handleMouseEvent(viewport, at, viewport->mapToGlobal(at), last ? Qt::NoButton : Qt::LeftButton,
                            first || last ? Qt::LeftButton : Qt::NoButton, type, Qt::NoModifier, m_timestamp);
        m_timestamp += 5;
    }
    viewport->hideBrushCursor(); // the ring would differ between frames compared pixel for pixel
}

void PaintSmokeTest::releaseAt(QPointF at) {
    VulkanViewport* viewport = m_window->viewport();
    qt_handleMouseEvent(viewport, at, viewport->mapToGlobal(at), Qt::NoButton, Qt::LeftButton,
                        QEvent::MouseButtonRelease, Qt::NoModifier, m_timestamp);
    m_timestamp += 5;
    viewport->hideBrushCursor();
}

QString PaintSmokeTest::checkTile(int bx, int by, int level, bool zero) {
    PaintController* paint = m_window->paint();
    const std::shared_ptr<PaintObject> object = paint->paintObject(0);
    const paint::ChannelStack* stack =
        object ? object->document.channel(paint::PaintChannel::Diffuse) : nullptr;
    if (stack == nullptr || !object->textures.contains(paint::PaintChannel::Diffuse)) {
        return QStringLiteral("the Diffuse channel is not set up");
    }
    std::vector<render::TextureRegion> regions;
    std::array<float, 4> top{};
    {
        const std::unique_lock<std::timed_mutex> lock = m_window->viewport()->tryLockMeshes();
        if (!lock.owns_lock()) {
            return QStringLiteral("wait");
        }
        const paint::TileKey key{kFirstUdim, static_cast<uint32_t>(by * (kSide / 64) + bx)};
        render::blockLevels(compositeBlock(*stack, key), bx, by, true, regions, top);
    }
    const render::TextureRegion& expected = regions[static_cast<std::size_t>(level)];
    std::vector<std::byte> gpu;
    QString error;
    const auto texture = object->textures.at(paint::PaintChannel::Diffuse)->texture(kFirstUdim);
    if (!m_window->viewport()->readLiveTexture(texture, level, expected.x, expected.y, expected.width,
                                               expected.height, gpu, &error)) {
        return QStringLiteral("the paint texture could not be read back: %1").arg(error);
    }
    if (gpu != expected.bytes) {
        std::size_t differing = 0;
        for (std::size_t i = 0; i < gpu.size() && i < expected.bytes.size(); ++i) {
            differing += gpu[i] == expected.bytes[i] ? 0 : 1;
        }
        return QStringLiteral(
                   "block (%1, %2) level %3 on the GPU differs from the composite in %4 of %5 bytes")
            .arg(bx)
            .arg(by)
            .arg(level)
            .arg(differing)
            .arg(expected.bytes.size());
    }
    const bool allZero = std::all_of(gpu.begin(), gpu.end(), [](std::byte b) { return b == std::byte{0}; });
    if (zero != allZero) {
        return zero ? QStringLiteral("block (%1, %2) is still painted").arg(bx).arg(by)
                    : QStringLiteral("block (%1, %2) holds no paint").arg(bx).arg(by);
    }
    m_log << QStringLiteral("GPU block (%1, %2) level %3 = composite").arg(bx).arg(by).arg(level);
    return {};
}

QString PaintSmokeTest::checkPaintedBlocks() {
    const std::array<std::array<int, 3>, 4> blocks = {{{kRedBlock[0], kRedBlock[1], 0},
                                                       {kRedBlock[0], kRedBlock[1], 3},
                                                       {kCrossBlock[0], kCrossBlock[1], 0},
                                                       {kCrossBlock[0], kCrossBlock[1], 5}}};
    for (const auto& [bx, by, level] : blocks) {
        if (const QString wrong = checkTile(bx, by, level, false); !wrong.isEmpty()) {
            return wrong;
        }
    }
    return {};
}

void PaintSmokeTest::buildSteps() {
    PaintController* paint = m_window->paint();
    const auto action = [this](const char* name) {
        return m_window->findChild<QAction*>(QLatin1String(name));
    };
    m_steps.push_back({QStringLiteral("unpainted"), [] {}, [this] { return idle(); }, Picture::Any,
                       QStringLiteral("plain")});
    m_steps.push_back({QStringLiteral("paint-mode"),
                       [action] {
                           if (QAction* mode = action("paint.mode")) {
                               mode->trigger();
                           }
                       },
                       [this, paint] {
                           if (!paint->paintMode()) {
                               return QStringLiteral("Paint Mode did not turn paint mode on");
                           }
                           if (m_window->viewport()->displayOptions().shading != render::ShadingMode::Lit) {
                               return QStringLiteral("paint mode did not turn lit shading on");
                           }
                           if (!m_window->materialDock()->isVisible()) {
                               return QStringLiteral("the Material panel did not open");
                           }
                           return idle();
                       },
                       Picture::Changes, QStringLiteral("lit")});
    m_steps.push_back(
        {QStringLiteral("channel"),
         [this, paint] {
             QString error;
             paint->setChannel(paint::PaintChannel::Diffuse);
             if (!paint->setupChannel(kSide, paint::defaultFormat(paint::PaintChannel::Diffuse), &error)) {
                 m_log << error;
             }
             paint->setColour({1.0f, 0.0f, 0.0f});
             paint->setBrush(paint::PaintBrushKind::Paint);
             paint->setSize(40.0f);
         },
         [this, paint] {
             if (paint->stack() == nullptr) {
                 return m_log.join(QStringLiteral(", "));
             }
             // QA 2026-10: the Material panel said a texture loaded into a painted channel
             // was shown; the paint layers cover it (the guide: painted channels replace the
             // texture).
             const auto* hint = m_window->materialDock()->findChild<QLabel*>(QStringLiteral("material.hint"));
             if (hint == nullptr || !hint->text().contains(QStringLiteral("paint layers"))) {
                 return QStringLiteral("the Material panel does not say the painted Diffuse shows its paint "
                                       "layers (\"%1\")")
                     .arg(hint != nullptr ? hint->text() : QString());
             }
             return idle();
         },
         Picture::Same, QStringLiteral("empty"), QStringLiteral("lit")});
    m_steps.push_back(
        {QStringLiteral("red-stroke"), [this] { stroke(pixelOf(0.2f, 0.52f), pixelOf(0.8f, 0.52f)); },
         [this] { return idle(); }, Picture::Changes, QStringLiteral("red"), QString(),
         [this, paint](const ReadbackImage& image) {
             // The path the app chose (ADR-023: the GPU where the renderer can, the CPU with
             // --paint-cpu) is the one the channel paints on, and no stroke fell back.
             const std::shared_ptr<PaintObject> object = paint->paintObject(0);
             const auto textures = object ? object->textures.find(paint::PaintChannel::Diffuse)
                                          : decltype(object->textures.end()){};
             if (!object || textures == object->textures.end() ||
                 textures->second->gpu() != paint->gpuPainting() || paint->fallbacks() != 0) {
                 return QStringLiteral("the channel does not paint on the path the app chose (GPU: %1)")
                     .arg(paint->gpuPainting());
             }
             // The GPU texture after the frame that recorded the stroke's patches.
             if (const QString wrong = checkTile(kRedBlock[0], kRedBlock[1], 0, false); !wrong.isEmpty()) {
                 return wrong;
             }
             if (const QString wrong = checkTile(kRedBlock[0], kRedBlock[1], 3, false); !wrong.isEmpty()) {
                 return wrong;
             }
             const QPointF at = pixelOf(0.5f, 0.52f);
             const render::Rgb8 c =
                 image.at(static_cast<int>(at.x() * image.width / m_window->viewport()->width()),
                          static_cast<int>(at.y() * image.height / m_window->viewport()->height()));
             return c.r > c.g + 40 && c.r > c.b + 40
                        ? QString()
                        : QStringLiteral("the stroke is not red on screen (%1, %2, %3)")
                              .arg(c.r)
                              .arg(c.g)
                              .arg(c.b);
         }});
    m_steps.push_back(
        {QStringLiteral("undo"), [this] { m_window->levels()->undo(); },
         [this, paint] {
             if (const QString busy = idle(); !busy.isEmpty()) {
                 return busy;
             }
             const paint::ChannelStack* stack = paint->stack();
             if (stack == nullptr || stack->layers().empty() ||
                 !stack->layers().front().texels.keys().empty()) {
                 return QStringLiteral("undo left paint in the layer");
             }
             return QString();
         },
         Picture::Same, QString(), QStringLiteral("empty"),
         [this](const ReadbackImage&) { return checkTile(kRedBlock[0], kRedBlock[1], 0, true); }});
    m_steps.push_back(
        {QStringLiteral("redo"), [this] { m_window->levels()->redo(); }, [this] { return idle(); },
         Picture::Same, QString(), QStringLiteral("red"),
         [this](const ReadbackImage&) { return checkTile(kRedBlock[0], kRedBlock[1], 0, false); }});
    m_steps.push_back({QStringLiteral("green-layer"),
                       [paint] {
                           paint->newLayer();
                           paint->setColour({0.0f, 1.0f, 0.0f});
                       },
                       [this, paint] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return paint->stack()->layers().size() == 2 ? QString()
                                                                       : QStringLiteral("no second layer");
                       },
                       Picture::Same, QString(), QStringLiteral("red")});
    m_steps.push_back(
        {QStringLiteral("green-stroke"), [this] { stroke(pixelOf(0.5f, 0.3f), pixelOf(0.5f, 0.75f)); },
         [this] { return idle(); }, Picture::Changes, QStringLiteral("normal"), QString(),
         [this](const ReadbackImage&) { return checkTile(kCrossBlock[0], kCrossBlock[1], 0, false); }});
    m_steps.push_back({QStringLiteral("multiply"),
                       [paint] { paint->setBlendMode(0, paint::BlendMode::Multiply); },
                       [this, paint] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return paint->stack()->layers().back().blend == paint::BlendMode::Multiply
                                      ? QString()
                                      : QStringLiteral("the blend mode did not change");
                       },
                       Picture::Changes, QStringLiteral("multiply"), QString(),
                       [this](const ReadbackImage&) {
                           if (const QString wrong = checkTile(kCrossBlock[0], kCrossBlock[1], 0, false);
                               !wrong.isEmpty()) {
                               return wrong;
                           }
                           return checkTile(kCrossBlock[0], kCrossBlock[1], 5, false);
                       }});
    // M4 review F3: the render thread restarts in the middle of a paint stroke (a surface
    // lost and made again). PaintController::resendAll queues every painted tile behind the
    // open stroke on the worker; the stroke must end as any other, and the new renderer's
    // textures must hold the composite, this stroke included. The stroke runs along the red
    // one: on the Multiply layer it darkens it.
    m_steps.push_back({QStringLiteral("restart-mid-stroke"),
                       [this] {
                           m_restartPhase = 0;
                           stroke(pixelOf(0.2f, 0.52f), pixelOf(0.8f, 0.52f), false);
                       },
                       [this]() -> QString {
                           VulkanViewport* viewport = m_window->viewport();
                           switch (m_restartPhase) {
                           case 0: // the press and the moves have reached the worker
                               if (m_window->strokes()->strokeInProgress()) {
                                   viewport->destroy(); // SurfaceAboutToBeDestroyed: the render thread stops
                                   m_restartPhase = 1;
                               }
                               return QStringLiteral("wait");
                           case 1:
                               viewport->create();
                               viewport->show();
                               m_restartPhase = 2;
                               return QStringLiteral("wait");
                           case 2:
                               if (viewport->isExposed() && viewport->rendererRunning()) {
                                   releaseAt(pixelOf(0.8f, 0.52f));
                                   m_restartPhase = 3;
                               }
                               return QStringLiteral("wait");
                           default: break;
                           }
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return workerDrained(); // the resend queued behind the stroke
                       },
                       Picture::Changes, QString(), QString(),
                       [this, paint](const ReadbackImage&) {
                           // On the GPU path the open stroke's GPU state went with the old renderer: it may
                           // finish on the CPU (ADR-023's fallback), once. The picture changed by the whole
                           // stroke and the new textures equal the composite, so no dab was lost.
                           if (paint->fallbacks() > 1) {
                               return QStringLiteral("%1 strokes fell back to the CPU after one restart")
                                   .arg(paint->fallbacks());
                           }
                           m_log << QStringLiteral("fallbacks %1").arg(paint->fallbacks());
                           if (const QString wrong = checkTile(kRedBlock[0], kRedBlock[1], 0, false);
                               !wrong.isEmpty()) {
                               return wrong;
                           }
                           return checkTile(kRedBlock[0], kRedBlock[1], 3, false);
                       }});
    buildProjectSteps();
}

void PaintSmokeTest::onFramePresented() {
    if (m_finished) {
        return;
    }
    if (!m_started) {
        if (++m_warmupFrames < kWarmupFrames || !m_window->viewport()->rendererRunning()) {
            m_window->viewport()->requestUpdate();
            return;
        }
        m_started = true;
        if (!load()) {
            finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, the plane could not be shown: %1")
                                                   .arg(m_log.join(QStringLiteral(", "))));
            return;
        }
        QTimer::singleShot(200, this, &PaintSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && m_window->viewport()->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &PaintSmokeTest::captureDone);
    }
}

void PaintSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void PaintSmokeTest::poll() {
    const QString result = m_steps[m_step].check();
    if (result == QStringLiteral("wait")) {
        return;
    }
    m_poll.stop();
    if (!result.isEmpty()) {
        finish(SmokeResult::BrokenPromise,
               QStringLiteral("FAIL, step '%1': %2").arg(m_steps[m_step].name, result));
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    viewport->requestReadback();
    m_captureRequested = true;
    viewport->requestUpdate();
}

void PaintSmokeTest::captureDone() {
    const Step& step = m_steps[m_step];
    const ReadbackImage image = m_window->viewport()->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }
    // A frame rendered before a layout change settled (Paint Mode re-arranges the panels, and the
    // viewport took two sizes on the way): read back the next one, at the viewport's size, rather
    // than compare frames of two sizes.
    const VulkanViewport* viewport = m_window->viewport();
    const double scale = viewport->devicePixelRatio();
    if (image.width != static_cast<int>(std::lround(viewport->width() * scale)) ||
        image.height != static_cast<int>(std::lround(viewport->height() * scale))) {
        m_window->viewport()->requestReadback();
        m_captureRequested = true;
        m_window->viewport()->requestUpdate();
        return;
    }
    const double changed = changedFraction(image.pixels, m_previous);
    m_log << QStringLiteral("%1 %2%").arg(step.name).arg(changed * 100.0, 0, 'f', 2);
    if (step.picture == Picture::Changes && changed < kChangedAtLeast) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': the picture did not change (%2 %)")
                                             .arg(step.name)
                                             .arg(changed * 100.0, 0, 'f', 3));
        return;
    }
    if (!step.sameAs.isEmpty()) {
        const auto saved = std::find_if(m_saved.begin(), m_saved.end(),
                                        [&step](const auto& entry) { return entry.first == step.sameAs; });
        const double differs = saved == m_saved.end() ? 1.0 : changedFraction(image.pixels, saved->second);
        if (differs > 0.0) {
            finish(SmokeResult::WrongColour,
                   QStringLiteral("FAIL, step '%1': %2 % differs from the frame '%3'")
                       .arg(step.name)
                       .arg(differs * 100.0, 0, 'f', 3)
                       .arg(step.sameAs));
            return;
        }
    }
    if (step.inspect) {
        if (const QString problem = step.inspect(image); !problem.isEmpty()) {
            finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': %2").arg(step.name, problem));
            return;
        }
    }
    if (!step.savedAs.isEmpty()) {
        m_saved.emplace_back(step.savedAs, image.pixels);
        if (!m_outputDirectory.isEmpty()) {
            QImage png(image.width, image.height, QImage::Format_RGB888);
            for (int y = 0; y < image.height; ++y) {
                for (int x = 0; x < image.width; ++x) {
                    const render::Rgb8 c = image.at(x, y);
                    png.setPixel(x, y, qRgb(c.r, c.g, c.b));
                }
            }
            const QString path = QDir(m_outputDirectory)
                                     .filePath(QStringLiteral("paint_%1_%2.png")
                                                   .arg(m_step, 2, 10, QLatin1Char('0'))
                                                   .arg(step.savedAs));
            if (!png.save(path)) {
                spdlog::warn("Could not save {}", path.toStdString());
            }
        }
    }
    if (validationErrorCount() > 0) {
        finish(SmokeResult::ValidationErrors,
               QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                   .arg(validationErrorCount()));
        return;
    }
    m_previous = image.pixels;
    if (++m_step < m_steps.size()) {
        runStep();
        return;
    }
    finish(
        SmokeResult::Pass,
        QStringLiteral("PASS, %1 paint steps: %2").arg(m_steps.size()).arg(m_log.join(QStringLiteral(", "))));
}

void PaintSmokeTest::finish(SmokeResult result, const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_poll.stop();
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
