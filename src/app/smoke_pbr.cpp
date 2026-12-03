#include "app/smoke_pbr.h"

#include "app/alpha_shelf.h"
#include "app/freeze_controller.h"
#include "app/golden_image.h"
#include "app/hotkeys.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/objects_dock.h"
#include "app/qt_paths.h"
#include "app/stencil_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/image/image.h"
#include "core/image/udim.h"
#include "core/math/mat4.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "io/image/image_io.h"
#include "render/ibl.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QGuiApplication>
#include <QImage>
#include <QLayout>
#include <QListWidget>
#include <QWindow>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

// Qt Test's key injection, exported by QtGui (see smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text = QString(),
                                    bool autorepeat = false, ushort count = 1);

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kSettleFrames = 2;
constexpr int kTimeoutMs = 240'000;
constexpr double kChangedAtLeast = 0.005; // 0.5 % of pixels differ: "the picture changed"
constexpr double kSameAtMost = 0.001;     // at most 0.1 % differ: "the same picture"
constexpr int kViewportWidth = 800;       // as the brush goldens (golden_brushes.h)
constexpr int kViewportHeight = 600;
constexpr int kLevels = 3; // a pixel's tolerance against a computed value
constexpr std::size_t kSphere = 0;
constexpr std::size_t kPlane = 1;

double changedFraction(const std::vector<render::Rgb8>& a, const std::vector<render::Rgb8>& b) {
    if (a.size() != b.size() || a.empty()) {
        return 1.0;
    }
    std::size_t changed = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const int d =
            std::max({std::abs(a[i].r - b[i].r), std::abs(a[i].g - b[i].g), std::abs(a[i].b - b[i].b)});
        changed += d > 4 ? 1 : 0;
    }
    return static_cast<double>(changed) / static_cast<double>(a.size());
}

int srgbByte(float linear) {
    const float c = std::clamp(linear, 0.0f, 1.0f);
    const float encoded = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<int>(std::lround(encoded * 255.0f));
}

int brightness(render::Rgb8 c) { return (299 * c.r + 587 * c.g + 114 * c.b) / 1000; }

// Empty if `got` is the display encoding of `linear` within kLevels, else what differs.
QString expectColour(render::Rgb8 got, Vec3 linear, const QString& where) {
    const int r = srgbByte(linear.x);
    const int g = srgbByte(linear.y);
    const int b = srgbByte(linear.z);
    if (std::abs(got.r - r) <= kLevels && std::abs(got.g - g) <= kLevels && std::abs(got.b - b) <= kLevels) {
        return {};
    }
    return QStringLiteral("%1 is (%2, %3, %4), expected (%5, %6, %7)")
        .arg(where)
        .arg(got.r)
        .arg(got.g)
        .arg(got.b)
        .arg(r)
        .arg(g)
        .arg(b);
}

// A plane of 2 x 1 world units facing +Z, its UVs (x + 1, y + 0.5): u 0..2 over two UDIM tiles.
Mesh udimPlane() {
    constexpr int kColumns = 8;
    constexpr int kRows = 4;
    Mesh mesh;
    for (int y = 0; y <= kRows; ++y) {
        for (int x = 0; x <= kColumns; ++x) {
            mesh.positions.push_back(
                {-1.0f + 2.0f * x / kColumns, -0.5f + static_cast<float>(y) / kRows, 0.0f});
        }
    }
    const auto at = [](int x, int y) { return static_cast<uint32_t>(y * (kColumns + 1) + x); };
    for (int y = 0; y < kRows; ++y) {
        for (int x = 0; x < kColumns; ++x) {
            const uint32_t quad[4] = {at(x, y), at(x + 1, y), at(x + 1, y + 1), at(x, y + 1)};
            mesh.addFace(quad);
            for (const uint32_t v : quad) {
                mesh.uvs.push_back({mesh.positions[v].x + 1.0f, mesh.positions[v].y + 0.5f});
            }
        }
    }
    return mesh;
}

} // namespace

PbrSmokeTest::PbrSmokeTest(MainWindow* window, QString outputDirectory, QString goldenDirectory,
                           bool writeGolden)
    : m_window(window), m_outputDirectory(std::move(outputDirectory)),
      m_goldenDirectory(std::move(goldenDirectory)), m_writeGolden(writeGolden) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(20);
    connect(&m_poll, &QTimer::timeout, this, &PbrSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &PbrSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
}

void PbrSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    // Lit shading opens the Material and Lights panels (main_window_paint.cpp): close them
    // again at once, so the viewport keeps the goldens' size (LESSON-UI-009).
    connect(m_window->lighting(), &LightingController::changed, this, [this] {
        for (QDockWidget* dock : m_window->findChildren<QDockWidget*>()) {
            dock->hide();
        }
    });
    // The goldens' viewport size, whatever the screen's scale factor (golden_brushes.h).
    for (QDockWidget* dock : m_window->findChildren<QDockWidget*>()) {
        dock->hide();
    }
    m_window->layout()->activate();
    QWidget* container = m_window->centralWidget();
    m_window->resize(m_window->size() + QSize(kViewportWidth, kViewportHeight) - container->size());
    m_window->activateWindow();
    m_window->viewport()->requestActivate();
    m_window->viewport()->requestUpdate();
}

bool PbrSmokeTest::load() {
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"sphere", MultiresMesh(makeQuadSphere(32)), true});
    scene->objects.push_back(SceneObject{"plane", MultiresMesh(udimPlane()), false});
    VulkanViewport* viewport = m_window->viewport();
    QString error;
    if (!viewport->setScene(scene, &error)) {
        m_log << error;
        return false;
    }
    render::DisplayOptions options = viewport->displayOptions();
    options.wireframe = false;
    options.grid = false;
    options.groundPlane = false;
    viewport->setDisplayOptions(options);
    viewport->frameAll();
    return true;
}

void PbrSmokeTest::key(int keyCode) {
    if (QWindow* focus = QGuiApplication::focusWindow()) {
        qt_handleKeyEvent(focus, QEvent::KeyPress, keyCode, Qt::NoModifier);
        qt_handleKeyEvent(focus, QEvent::KeyRelease, keyCode, Qt::NoModifier);
        return;
    }
    // Not active: shortcuts cannot fire. Trigger the command the key is bound to.
    const QKeySequence pressed(QKeyCombination(Qt::NoModifier, static_cast<Qt::Key>(keyCode)));
    for (QAction* action : m_window->hotkeys()->actions()) {
        if (action->shortcut() == pressed) {
            m_log << QStringLiteral("(the window was not active: %1 triggered directly)")
                         .arg(action->objectName());
            action->trigger();
            return;
        }
    }
}

void PbrSmokeTest::setLighting(float environmentIntensity, bool keyLight) {
    LightRig rig = m_window->lighting()->rig();
    for (DirectionalLight& light : rig.lights) {
        light.enabled = false;
    }
    if (keyLight) { // white, from the camera
        rig.light(RigLight::Key) = {true, 0.0f, 0.0f, {1.0f, 1.0f, 1.0f}, 1.0f};
    }
    rig.followCamera = true;
    rig.environmentIntensity = environmentIntensity;
    rig.environmentRotationDegrees = 0.0f;
    rig.exposure = 0.0f;
    rig.toneMapping = false; // values pass unchanged, so pixels can be computed
    m_window->lighting()->setRig(rig);
}

void PbrSmokeTest::setConstantEnvironment(float radiance) {
    m_window->lighting()->setEnvironmentImage(
        std::make_shared<render::EquirectImage>(
            render::constantEnvironment(64, 32, {radiance, radiance, radiance})),
        QStringLiteral("constant %1").arg(radiance));
}

void PbrSmokeTest::setMaterialOf(std::size_t object, Vec3 diffuse, float specular, float gloss,
                                 float reflection) {
    Material material = defaultMaterial();
    material.channel(MaterialChannel::Diffuse).value = diffuse;
    material.channel(MaterialChannel::Specular).value = {specular, specular, specular};
    material.channel(MaterialChannel::Gloss).value = {gloss, gloss, gloss};
    material.channel(MaterialChannel::Reflection).value = {reflection, reflection, reflection};
    m_window->materials()->setMaterialOf(object, material);
}

QString PbrSmokeTest::waitForLighting() const {
    return m_window->lighting()->environmentBusy() || m_window->levels()->busy() ? QStringLiteral("wait")
                                                                                 : QString();
}

std::pair<int, int> PbrSmokeTest::sphereSpan(const ReadbackImage& image) const {
    const int y = image.height / 2;
    int first = -1;
    int last = -1;
    for (int x = 0; x < image.width; ++x) {
        if (!(image.at(x, y) == render::kBackgroundColor)) {
            first = first < 0 ? x : first;
            last = x;
        }
    }
    return first < 0 ? std::pair{0, 0} : std::pair{(first + last) / 2, (last - first) / 2};
}

void PbrSmokeTest::buildSteps() {
    const Vec3 albedo{0.8f, 0.4f, 0.2f};
    LightingController* lighting = m_window->lighting();
    const auto lit = [lighting] { return lighting->shading() == render::ShadingMode::Lit; };

    m_steps.push_back({QStringLiteral("matcap"), [] {}, [this] { return waitForLighting(); }, Picture::Any,
                       QStringLiteral("matcap")});
    // §10 Lit (PBR) through its hotkey; a constant environment's irradiance is the constant.
    m_steps.push_back(
        {QStringLiteral("lit-diffuse"),
         [this, albedo] {
             setConstantEnvironment(0.5f);
             setLighting(1.0f, false);
             setMaterialOf(kSphere, albedo, 0.0f, 0.5f, 0.0f);
             key(Qt::Key_L);
         },
         [this, lit] { return lit() ? waitForLighting() : QStringLiteral("L did not turn lit shading on"); },
         Picture::Changes, QStringLiteral("lit-diffuse"), QString(),
         [this, albedo](const ReadbackImage& image) {
             const auto [centre, radius] = sphereSpan(image);
             if (radius < 50) {
                 return QStringLiteral("the sphere is not on the frame's middle row");
             }
             const int y = image.height / 2;
             const Vec3 expected = albedo * 0.5f;
             const std::pair<int, int> points[] = {{0, 0},           {-radius / 2, 0}, {radius / 2, 0},
                                                   {0, -radius / 2}, {0, radius / 2},  {radius * 4 / 5, 0}};
             for (const auto& [dx, dy] : points) {
                 const QString wrong = expectColour(image.at(centre + dx, y + dy), expected,
                                                    QStringLiteral("the pixel at (%1, %2)").arg(dx).arg(dy));
                 if (!wrong.isEmpty()) {
                     return wrong;
                 }
             }
             m_log << QStringLiteral("diffuse under a constant environment: every sampled pixel (%1, %2, %3)")
                          .arg(image.at(centre, y).r)
                          .arg(image.at(centre, y).g)
                          .arg(image.at(centre, y).b);
             return QString();
         }});
    m_steps.push_back({QStringLiteral("matcap-again"), [this] { key(Qt::Key_L); },
                       [lit] { return lit() ? QStringLiteral("wait") : QString(); }, Picture::Changes,
                       QString(), QStringLiteral("matcap")});
    m_steps.push_back({QStringLiteral("lit-specular"),
                       [this, albedo] {
                           setMaterialOf(kSphere, albedo, 0.04f, 0.5f, 1.0f);
                           key(Qt::Key_L);
                       },
                       [this, lit] { return lit() ? waitForLighting() : QStringLiteral("wait"); },
                       Picture::Changes, QStringLiteral("lit-specular"), QString(),
                       [this, albedo](const ReadbackImage& image) {
                           const auto [centre, radius] = sphereSpan(image);
                           // At the centre N = V: 0.5 (albedo (1 - 0.04) + 0.04 A + B).
                           const Vec2 ab = render::integrateBrdf(1.0f, 0.5f, 1024);
                           const float specular = 0.04f * ab.x + ab.y;
                           const Vec3 expected = (albedo * 0.96f + Vec3{specular, specular, specular}) * 0.5f;
                           m_log << QStringLiteral("split sum at N.V 1, roughness 0.5: A %1, B %2")
                                        .arg(ab.x, 0, 'f', 4)
                                        .arg(ab.y, 0, 'f', 4);
                           return radius < 50 ? QStringLiteral("no sphere")
                                              : expectColour(image.at(centre, image.height / 2), expected,
                                                             QStringLiteral("the centre"));
                       }});
    m_steps.push_back(
        {QStringLiteral("key-light"),
         [this] {
             setLighting(0.0f, true);
             setMaterialOf(kSphere, {0.5f, 0.5f, 0.5f}, 0.0f, 0.5f, 0.0f);
         },
         [this] { return waitForLighting(); }, Picture::Changes, QStringLiteral("key-light"), QString(),
         [this](const ReadbackImage& image) {
             const auto [centre, radius] = sphereSpan(image);
             const int y = image.height / 2;
             if (radius < 50) {
                 return QStringLiteral("no sphere");
             }
             const QString wrong =
                 expectColour(image.at(centre, y), {0.5f, 0.5f, 0.5f}, QStringLiteral("the centre"));
             const int rim = brightness(image.at(centre + radius * 9 / 10, y));
             if (!wrong.isEmpty()) {
                 return wrong;
             }
             return rim < brightness(image.at(centre, y)) - 30
                        ? QString()
                        : QStringLiteral("the rim (%1) is not darker than the centre").arg(rim);
         }});
    // §7 / ADR-014: the freeze overlay draws over lit shading too.
    m_steps.push_back(
        {QStringLiteral("freeze-lit"), [this] { m_window->freeze()->invert(); },
         [this] { return waitForLighting(); }, Picture::Changes, QStringLiteral("frozen"), QString(),
         [this](const ReadbackImage& image) {
             const auto [centre, radius] = sphereSpan(image);
             const int y = image.height / 2;
             const int half =
                 std::max(1, static_cast<int>(m_window->viewport()->displayOptions().freezeStripePixels / 2));
             int striped = 0;
             int samples = 0;
             for (int x = centre - radius / 2; x < centre + radius / 2; ++x) {
                 ++samples;
                 striped +=
                     std::abs(brightness(image.at(x, y)) - brightness(image.at(x + half, y))) > 20 ? 1 : 0;
             }
             return striped * 4 > samples ? QString() : QStringLiteral("no stripes on the frozen lit sphere");
         }});
    m_steps.push_back({QStringLiteral("freeze-clear"), [this] { m_window->freeze()->clear(); },
                       [this] { return waitForLighting(); }, Picture::Changes, QString(),
                       QStringLiteral("key-light")});
    // §5: the stencil overlay draws over lit shading.
    m_steps.push_back(
        {QStringLiteral("stencil-lit"),
         [this] {
             const auto& stencils = m_window->stencils()->items();
             if (!stencils.empty()) {
                 m_window->stencil()->choose(stencils.front().name);
             }
             m_window->stencil()->setVisible(true);
         },
         [this] { return m_window->stencil()->hasStencil() ? QString() : QStringLiteral("no stencil"); },
         Picture::Changes});
    m_steps.push_back({QStringLiteral("stencil-hidden"), [this] { m_window->stencil()->setVisible(false); },
                       [] { return QString(); }, Picture::Changes, QString(), QStringLiteral("key-light")});
    // UDIM: a texture set chosen through one tile's file; each pixel samples its own tile.
    m_steps.push_back(
        {QStringLiteral("udim-plane"),
         [this] {
             VulkanViewport* viewport = m_window->viewport();
             viewport->setObjectVisible(kSphere, false);
             viewport->setObjectVisible(kPlane, true);
             viewport->frameAll();
             setConstantEnvironment(1.0f);
             setLighting(1.0f, false);
             setMaterialOf(kPlane, {1.0f, 1.0f, 1.0f}, 0.0f, 0.5f, 0.0f);
             const Vec3 colours[2] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}};
             for (int tile = 0; tile < 2; ++tile) {
                 std::string error;
                 std::optional<Image> image =
                     Image::create(8, 8, 3, PixelType::UInt8, error, ColorSpace::Srgb);
                 for (int y = 0; image && y < 8; ++y) {
                     for (int x = 0; x < 8; ++x) {
                         image->setSample(x, y, 0, colours[tile].x);
                         image->setSample(x, y, 1, colours[tile].y);
                         image->setSample(x, y, 2, colours[tile].z);
                     }
                 }
                 const QString path = m_tiles.filePath(QStringLiteral("tile.%1.png").arg(kFirstUdim + tile));
                 if (!image || !io::writeImage(toPath(path), *image).empty()) {
                     m_log << QStringLiteral("could not write %1").arg(path);
                 }
             }
             m_window->objectsDock()->list()->setCurrentRow(static_cast<int>(kPlane));
             QString error;
             if (!m_window->materials()->setChannelTexture(
                     MaterialChannel::Diffuse, m_tiles.filePath(QStringLiteral("tile.1001.png")), &error)) {
                 m_log << error;
             }
         },
         [this] {
             const std::string texture =
                 m_window->materials()->material().channel(MaterialChannel::Diffuse).texture;
             if (texture.find("<UDIM>") == std::string::npos) {
                 return QStringLiteral("the tile file did not become a UDIM set (%1; %2)")
                     .arg(QString::fromStdString(texture), m_log.join(QStringLiteral(", ")));
             }
             if (m_window->materials()->loading()) {
                 return QStringLiteral("wait"); // the tiles are read on a worker thread
             }
             return waitForLighting();
         },
         Picture::Changes, QStringLiteral("udim"), QString(),
         [this](const ReadbackImage& image) {
             const Camera& camera = m_window->viewport()->camera();
             const Mat4 viewProjection =
                 camera.viewProjection(static_cast<float>(image.width) / image.height);
             const auto pixelOf = [&](Vec3 p) {
                 const Vec3 ndc = transformPoint(viewProjection, p);
                 return std::pair{static_cast<int>((ndc.x * 0.5f + 0.5f) * image.width),
                                  static_cast<int>((ndc.y * 0.5f + 0.5f) * image.height)};
             };
             const auto [lx, ly] = pixelOf({-0.5f, 0.0f, 0.0f}); // u 0.5: tile 1001
             const auto [rx, ry] = pixelOf({0.5f, 0.0f, 0.0f});  // u 1.5: tile 1002
             QString wrong = expectColour(image.at(lx, ly), {1.0f, 0.0f, 0.0f}, QStringLiteral("tile 1001"));
             if (wrong.isEmpty()) {
                 wrong = expectColour(image.at(rx, ry), {0.0f, 1.0f, 0.0f}, QStringLiteral("tile 1002"));
             }
             return wrong;
         }});
    // The golden: the default studio environment and lights, tone mapped.
    m_steps.push_back({QStringLiteral("golden"),
                       [this] {
                           VulkanViewport* viewport = m_window->viewport();
                           viewport->setObjectVisible(kPlane, false);
                           viewport->setObjectVisible(kSphere, true);
                           viewport->camera() = Camera{};
                           viewport->frameAll();
                           LightRig rig = defaultLightRig();
                           m_window->lighting()->setRig(rig);
                           m_window->lighting()->setEnvironmentFile(QString()); // the default studio
                           setMaterialOf(kSphere, {0.55f, 0.22f, 0.12f}, 0.04f, 0.6f, 1.0f);
                       },
                       [this] { return waitForLighting(); }, Picture::Changes, QStringLiteral("golden"),
                       QString(), [this](const ReadbackImage& image) { return checkGolden(image); }});
    addViewModeSteps(); // smoke_pbr_view_modes.cpp
}

QString PbrSmokeTest::checkGolden(const ReadbackImage& image) {
    QString error;
    const std::optional<QImage> reduced = reduceFrame(image, kGoldenWidth, kGoldenHeight, error);
    if (!reduced) {
        return error;
    }
    if (!m_outputDirectory.isEmpty()) {
        reduced->save(QDir(m_outputDirectory).filePath(QStringLiteral("pbr_golden_reduced.png")));
    }
    if (m_goldenDirectory.isEmpty()) {
        m_log << QStringLiteral("golden not compared (no --golden-dir)");
        return {};
    }
    const QString reference = QDir(m_goldenDirectory).filePath(QStringLiteral("pbr_sphere.png"));
    if (m_writeGolden) {
        m_log << QStringLiteral("wrote %1").arg(reference);
        return reduced->save(reference) ? QString() : QStringLiteral("cannot write %1").arg(reference);
    }
    const QImage stored(reference);
    if (stored.isNull() || stored.size() != reduced->size()) {
        return QStringLiteral("no usable reference %1").arg(reference);
    }
    const GoldenDifference d =
        compareImages(*reduced, stored.convertToFormat(QImage::Format_RGB888), kGoldenPixelTolerance, 3);
    m_log << QStringLiteral("golden: mean difference %1, %2 % of pixels over %3")
                 .arg(d.mean, 0, 'f', 3)
                 .arg(d.outliers * 100.0, 0, 'f', 3)
                 .arg(kGoldenPixelTolerance);
    if (d.mean > kGoldenMeanTolerance || d.outliers > kGoldenOutlierFraction) {
        return QStringLiteral("the lit sphere differs from %1: mean %2 (at most %3), %4 % of pixels over %5")
            .arg(reference)
            .arg(d.mean, 0, 'f', 3)
            .arg(kGoldenMeanTolerance)
            .arg(d.outliers * 100.0, 0, 'f', 3)
            .arg(kGoldenPixelTolerance);
    }
    return {};
}

void PbrSmokeTest::onFramePresented() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    if (!m_started) {
        if (!viewport->rendererRunning() || ++m_warmupFrames < kWarmupFrames) {
            viewport->requestUpdate();
            return;
        }
        m_started = true;
        if (!load()) {
            finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, the scene could not be shown: %1")
                                                   .arg(m_log.join(QStringLiteral(", "))));
            return;
        }
        QTimer::singleShot(0, this, &PbrSmokeTest::runStep);
        return;
    }
    if (m_settleFrames > 0) {
        if (--m_settleFrames == 0) {
            viewport->requestReadback();
            m_captureRequested = true;
        }
        viewport->requestUpdate();
        return;
    }
    if (m_captureRequested && viewport->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &PbrSmokeTest::captureDone);
    }
}

void PbrSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void PbrSmokeTest::poll() {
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
    // A few frames with the new state (uploads happen on the first), then the readback.
    m_settleFrames = kSettleFrames;
    m_window->viewport()->requestUpdate();
}

void PbrSmokeTest::captureDone() {
    const Step& step = m_steps[m_step];
    const ReadbackImage image = m_window->viewport()->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }
    if (!m_outputDirectory.isEmpty()) {
        const QString path =
            QDir(m_outputDirectory)
                .filePath(
                    QStringLiteral("pbr_%1_%2.png").arg(m_step, 2, 10, QLatin1Char('0')).arg(step.name));
        if (!frameImage(image).save(path)) {
            spdlog::warn("Could not save {}", path.toStdString());
        }
    }
    const double changed = changedFraction(image.pixels, m_previous);
    m_log << QStringLiteral("%1 %2%").arg(step.name).arg(changed * 100.0, 0, 'f', 1);
    if (step.picture == Picture::Changes && changed < kChangedAtLeast) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': the picture did not change (%2 %)")
                                             .arg(step.name)
                                             .arg(changed * 100.0, 0, 'f', 2));
        return;
    }
    if (!step.sameAs.isEmpty()) {
        const auto saved = std::find_if(m_saved.begin(), m_saved.end(),
                                        [&step](const auto& entry) { return entry.first == step.sameAs; });
        const double differs = saved == m_saved.end() ? 1.0 : changedFraction(image.pixels, saved->second);
        if (differs > kSameAtMost) {
            finish(SmokeResult::WrongColour,
                   QStringLiteral("FAIL, step '%1': %2 % differs from the frame '%3'")
                       .arg(step.name)
                       .arg(differs * 100.0, 0, 'f', 2)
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
    finish(SmokeResult::Pass, QStringLiteral("PASS, %1 lit-shading steps: %2")
                                  .arg(m_steps.size())
                                  .arg(m_log.join(QStringLiteral(", "))));
}

void PbrSmokeTest::finish(SmokeResult result, const QString& message) {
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
