// `cumadh --smoke-pbr` step 10: the view modes (MUDBOX_PARITY §10 "Shading: Matcap (with
// library), ... Flat"; "Viewport filters: Ambient Occlusion (SSAO) ... Cavity"; ADR-035).
// See smoke_pbr.h for what each step checks.

#include "app/alpha_shelf.h"
#include "app/colour_theme.h"
#include "app/hotkeys.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/smoke_pbr.h"
#include "app/view_modes_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/viewport_filters_dock.h"
#include "core/math/mat4.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QListWidget>
#include <QScreen>
#include <QScrollBar>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace cumadh::app {
namespace {

constexpr float kSphereRadius = 0.5f;
constexpr float kSphereCentreZ = -0.15f; // sunk: the crease ring lies on the plane (z = 0)
constexpr int kCreaseDarkerBy = 8;       // brightness levels AO must take off at the crease
constexpr int kOpenTolerance = 2;        // and at most this at the open corner

// A 4 x 4 plane at z = 0 facing +Z, 16 x 16 quads.
Mesh viewModesPlane() {
    constexpr int kQuads = 16;
    Mesh mesh;
    for (int y = 0; y <= kQuads; ++y) {
        for (int x = 0; x <= kQuads; ++x) {
            mesh.positions.push_back({-2.0f + 4.0f * x / kQuads, -2.0f + 4.0f * y / kQuads, 0.0f});
        }
    }
    const auto at = [](int x, int y) { return static_cast<uint32_t>(y * (kQuads + 1) + x); };
    for (int y = 0; y < kQuads; ++y) {
        for (int x = 0; x < kQuads; ++x) {
            const uint32_t quad[4] = {at(x, y), at(x + 1, y), at(x + 1, y + 1), at(x, y + 1)};
            mesh.addFace(quad);
        }
    }
    return mesh;
}

// A coarse quad sphere (96 faces: facets show) of kSphereRadius, centred below the plane.
Mesh sunkSphere() {
    Mesh mesh = makeQuadSphere(4);
    for (Vec3& p : mesh.positions) {
        p = p * kSphereRadius + Vec3{0.0f, 0.0f, kSphereCentreZ};
    }
    return mesh;
}

int brightness(render::Rgb8 c) { return (299 * c.r + 587 * c.g + 114 * c.b) / 1000; }

struct Projector {
    Mat4 viewProjection;
    int width = 0;
    int height = 0;

    std::pair<int, int> operator()(Vec3 p) const {
        const Vec3 ndc = transformPoint(viewProjection, p);
        return {std::clamp(static_cast<int>((ndc.x * 0.5f + 0.5f) * width), 0, width - 1),
                std::clamp(static_cast<int>((ndc.y * 0.5f + 0.5f) * height), 0, height - 1)};
    }
};

render::Rgb8 pixelIn(const std::vector<render::Rgb8>& frame, int width, std::pair<int, int> at) {
    return frame[static_cast<std::size_t>(at.second) * width + at.first];
}

// On the row through the sphere's middle, across the cap: the share of neighbouring pixels
// that are equal, and how many steps of more than 3 levels there are.
std::pair<double, int> rowRuns(const std::vector<render::Rgb8>& frame, int width, int y, int x0, int x1) {
    int equal = 0;
    int steps = 0;
    for (int x = x0; x < x1; ++x) {
        const render::Rgb8 a = frame[static_cast<std::size_t>(y) * width + x];
        const render::Rgb8 b = frame[static_cast<std::size_t>(y) * width + x + 1];
        equal += a == b ? 1 : 0;
        steps += std::abs(brightness(a) - brightness(b)) > 3 ? 1 : 0;
    }
    return {static_cast<double>(equal) / std::max(1, x1 - x0), steps};
}

// Every pixel that shows the background in `before` shows it in `after` too (the filters
// leave the background alone).
bool backgroundKept(const std::vector<render::Rgb8>& before, const std::vector<render::Rgb8>& after) {
    if (before.size() != after.size()) {
        return false;
    }
    for (std::size_t i = 0; i < before.size(); ++i) {
        if (before[i] == render::kBackgroundColor && !(after[i] == render::kBackgroundColor)) {
            return false;
        }
    }
    return true;
}

} // namespace

void PbrSmokeTest::trigger(const QString& commandId) {
    if (QAction* action = m_window->hotkeys()->action(commandId)) {
        action->trigger();
    } else {
        m_log << QStringLiteral("no command %1").arg(commandId);
    }
}

const std::vector<render::Rgb8>* PbrSmokeTest::savedFrame(const QString& name) const {
    const auto saved = std::find_if(m_saved.begin(), m_saved.end(),
                                    [&name](const auto& entry) { return entry.first == name; });
    return saved == m_saved.end() ? nullptr : &saved->second;
}

void PbrSmokeTest::addViewModeSteps() {
    LightingController* lighting = m_window->lighting();
    ViewModesController* viewModes = m_window->viewModes();
    const auto shadingIs = [lighting](render::ShadingMode mode) {
        return [lighting, mode] {
            return lighting->shading() == mode ? QString() : QStringLiteral("the shading did not change");
        };
    };
    const auto projector = [this](const ReadbackImage& image) {
        return Projector{m_window->viewport()->camera().viewProjection(static_cast<float>(image.width) /
                                                                       static_cast<float>(image.height)),
                         image.width, image.height};
    };
    // The frame must equal the matcap frame exactly: the filters off draw as before them.
    const auto exactlyMatcap = [this](const ReadbackImage& image) {
        const std::vector<render::Rgb8>* matcap = savedFrame(QStringLiteral("view-matcap"));
        if (matcap == nullptr || *matcap != image.pixels) {
            return QStringLiteral("not exactly the matcap frame");
        }
        return QString();
    };

    m_steps.push_back({QStringLiteral("view-matcap"),
                       [this] {
                           trigger(QStringLiteral("view.shadingMatcap"));
                           auto scene = std::make_shared<Scene>();
                           scene->objects.push_back(
                               SceneObject{"plane", MultiresMesh(viewModesPlane()), true});
                           scene->objects.push_back(SceneObject{"sphere", MultiresMesh(sunkSphere()), true});
                           VulkanViewport* viewport = m_window->viewport();
                           QString error;
                           if (!viewport->setScene(scene, &error)) {
                               m_log << error;
                           }
                           viewport->camera() = Camera{};
                           viewport->frameAll();
                       },
                       [this, shadingIs] {
                           return m_window->levels()->busy() ? QStringLiteral("wait")
                                                             : shadingIs(render::ShadingMode::Matcap)();
                       },
                       Picture::Changes, QStringLiteral("view-matcap")});

    m_steps.push_back(
        {QStringLiteral("view-flat"), [this] { trigger(QStringLiteral("view.shadingFlat")); },
         shadingIs(render::ShadingMode::Flat), Picture::Changes, QString(), QString(),
         [this, projector](const ReadbackImage& image) {
             const Projector project = projector(image);
             const auto [x0, y] = project({-0.35f, 0.0f, 0.15f});
             const auto [x1, unused] = project({0.35f, 0.0f, 0.15f});
             if (x1 - x0 < 40) {
                 return QStringLiteral("the sphere spans only %1 pixels").arg(x1 - x0);
             }
             const auto [flatEqual, flatSteps] = rowRuns(image.pixels, image.width, y, x0, x1);
             const std::vector<render::Rgb8>* matcap = savedFrame(QStringLiteral("view-matcap"));
             const auto [matcapEqual, matcapSteps] = rowRuns(*matcap, image.width, y, x0, x1);
             m_log << QStringLiteral("flat row: %1 % equal neighbours, %2 steps (matcap %3 %, %4)")
                          .arg(flatEqual * 100.0, 0, 'f', 0)
                          .arg(flatSteps)
                          .arg(matcapEqual * 100.0, 0, 'f', 0)
                          .arg(matcapSteps);
             if (flatEqual < 0.6 || flatEqual < matcapEqual + 0.2 || flatSteps < 2) {
                 return QStringLiteral("the sphere does not show facets (%1 % equal, %2 steps)")
                     .arg(flatEqual * 100.0, 0, 'f', 0)
                     .arg(flatSteps);
             }
             return QString();
         }});

    m_steps.push_back(
        {QStringLiteral("view-red-wax"),
         [this] {
             trigger(QStringLiteral("view.shadingMatcap"));
             trigger(QStringLiteral("view.matcapRedWax"));
         },
         [viewModes, shadingIs] {
             return viewModes->matcap() == render::MatcapStyle::RedWax
                        ? shadingIs(render::ShadingMode::Matcap)()
                        : QStringLiteral("wait");
         },
         Picture::Changes, QString(), QString(),
         [projector](const ReadbackImage& image) {
             const render::Rgb8 c = image.at(projector(image)({0.0f, 0.0f, 0.3f}).first,
                                             projector(image)({0.0f, 0.0f, 0.3f}).second);
             return c.r > 2 * c.g && c.r > 2 * c.b
                        ? QString()
                        : QStringLiteral("the sphere is not red wax (%1, %2, %3)").arg(c.r).arg(c.g).arg(c.b);
         }});
    m_steps.push_back(
        {QStringLiteral("view-clay-again"), [this] { trigger(QStringLiteral("view.matcapClay")); },
         [viewModes] {
             return viewModes->matcap() == render::MatcapStyle::Clay ? QString() : QStringLiteral("wait");
         },
         Picture::Changes, QString(), QStringLiteral("view-matcap"), exactlyMatcap});

    // The crease: on the plane just outside the ring where the sphere meets it, towards +x.
    const float ring = std::sqrt(kSphereRadius * kSphereRadius - kSphereCentreZ * kSphereCentreZ);
    m_steps.push_back(
        {QStringLiteral("view-ao"), [this] { trigger(QStringLiteral("view.ambientOcclusion")); },
         [viewModes] { return viewModes->filters().ambientOcclusion ? QString() : QStringLiteral("wait"); },
         Picture::Changes, QString(), QString(),
         [this, projector, ring](const ReadbackImage& image) {
             const Projector project = projector(image);
             const std::vector<render::Rgb8>& matcap = *savedFrame(QStringLiteral("view-matcap"));
             const auto crease = project({ring + 0.03f, 0.0f, 0.0f});
             const auto open = project({1.7f, 1.7f, 0.0f});
             const int creaseDrop = brightness(pixelIn(matcap, image.width, crease)) -
                                    brightness(pixelIn(image.pixels, image.width, crease));
             const int openChange = std::abs(brightness(pixelIn(matcap, image.width, open)) -
                                             brightness(pixelIn(image.pixels, image.width, open)));
             m_log << QStringLiteral("AO: crease %1 levels darker, open corner %2")
                          .arg(creaseDrop)
                          .arg(openChange);
             if (creaseDrop < kCreaseDarkerBy) {
                 return QStringLiteral("the crease is only %1 levels darker").arg(creaseDrop);
             }
             if (openChange > kOpenTolerance) {
                 return QStringLiteral("the open corner changed by %1 levels").arg(openChange);
             }
             if (!backgroundKept(matcap, image.pixels)) {
                 return QStringLiteral("the background changed");
             }
             return QString();
         }});
    m_steps.push_back(
        {QStringLiteral("view-ao-off"), [this] { trigger(QStringLiteral("view.ambientOcclusion")); },
         [viewModes] { return viewModes->filters().any() ? QStringLiteral("wait") : QString(); },
         Picture::Changes, QString(), QStringLiteral("view-matcap"), exactlyMatcap});
    // Cavity darkens the crease too (its curvature is far past the facets' dead zone); only a
    // thin line changes, so the frame is not required to change by kChangedAtLeast.
    m_steps.push_back(
        {QStringLiteral("view-cavity"), [this] { trigger(QStringLiteral("view.cavity")); },
         [viewModes] { return viewModes->filters().cavity ? QString() : QStringLiteral("wait"); },
         Picture::Any, QString(), QString(),
         [this, projector, ring](const ReadbackImage& image) {
             const std::vector<render::Rgb8>& matcap = *savedFrame(QStringLiteral("view-matcap"));
             if (*savedFrame(QStringLiteral("view-matcap")) == image.pixels) {
                 return QStringLiteral("the picture did not change");
             }
             // The darkest pixel just around the ring towards +x, against the matcap frame.
             const Projector project = projector(image);
             int drop = 0;
             for (float d = -0.02f; d <= 0.04f; d += 0.004f) {
                 const auto at = project({ring + d, 0.0f, 0.0f});
                 drop = std::max(drop, brightness(pixelIn(matcap, image.width, at)) -
                                           brightness(pixelIn(image.pixels, image.width, at)));
             }
             m_log << QStringLiteral("cavity: crease %1 levels darker").arg(drop);
             if (drop < kCreaseDarkerBy) {
                 return QStringLiteral("the crease is only %1 levels darker").arg(drop);
             }
             return backgroundKept(matcap, image.pixels) ? QString()
                                                         : QStringLiteral("the background changed");
         }});
    m_steps.push_back(
        {QStringLiteral("view-cavity-off"), [this] { trigger(QStringLiteral("view.cavity")); },
         [viewModes] { return viewModes->filters().any() ? QStringLiteral("wait") : QString(); },
         Picture::Any, QString(), QStringLiteral("view-matcap"), exactlyMatcap});
    if (!m_outputDirectory.isEmpty()) {
        addGallerySteps();
    }
}

// With --smoke-output only: the starter head in every mode and matcap, and the Viewport
// Filters panel in the Light and Dark themes, for a person to look at. Nothing is checked
// beyond the frames' readback and the validation layer.
void PbrSmokeTest::addGallerySteps() {
    ViewModesController* viewModes = m_window->viewModes();
    const auto none = [] { return QString(); };
    m_steps.push_back({QStringLiteral("gallery-head-matcap"),
                       [this] {
                           QString error;
                           const QString head =
                               QDir(defaultAssetsDirectory()).filePath(QStringLiteral("starters/Head.obj"));
                           if (!m_window->importMeshFile(head, &error)) {
                               m_log << error;
                           }
                           m_window->viewport()->camera() = Camera{};
                           m_window->viewport()->frameAll();
                       },
                       [this] { return m_window->levels()->busy() ? QStringLiteral("wait") : QString(); },
                       Picture::Any});
    m_steps.push_back({QStringLiteral("gallery-head-lit"),
                       [this] { trigger(QStringLiteral("view.litShading")); },
                       [this] { return waitForLighting(); }, Picture::Any});
    m_steps.push_back({QStringLiteral("gallery-head-flat"),
                       [this] { trigger(QStringLiteral("view.shadingFlat")); }, none, Picture::Any});
    for (const render::MatcapStyle style : render::kMatcapStyles) {
        QString id = QString::fromLatin1(render::matcapId(style));
        id[0] = id[0].toUpper();
        m_steps.push_back({QStringLiteral("gallery-matcap-%1").arg(id),
                           [this, id] {
                               trigger(QStringLiteral("view.shadingMatcap"));
                               trigger(QStringLiteral("view.matcap%1").arg(id));
                           },
                           none, Picture::Any});
    }
    m_steps.push_back({QStringLiteral("gallery-head-clay"),
                       [this] { trigger(QStringLiteral("view.matcapClay")); }, none, Picture::Any});
    m_steps.push_back(
        {QStringLiteral("gallery-head-ao"), [this] { trigger(QStringLiteral("view.ambientOcclusion")); },
         [viewModes] { return viewModes->filters().ambientOcclusion ? QString() : QStringLiteral("wait"); },
         Picture::Any});
    m_steps.push_back({QStringLiteral("gallery-head-cavity"),
                       [this] {
                           trigger(QStringLiteral("view.ambientOcclusion"));
                           trigger(QStringLiteral("view.cavity"));
                       },
                       none, Picture::Any});
    m_steps.push_back({QStringLiteral("gallery-head-ao-cavity"),
                       [this] { trigger(QStringLiteral("view.ambientOcclusion")); }, none, Picture::Any});
    // The panel, open in its place, in both themes: QScreen::grabWindow, since QWidget::grab
    // cannot capture the Vulkan viewport.
    m_steps.push_back(
        {QStringLiteral("gallery-panel"),
         [this] {
             m_window->viewportFiltersDock()->show();
             m_window->viewportFiltersDock()->raise();
         },
         none, Picture::Any, QString(), QString(),
         [this](const ReadbackImage&) {
             for (const auto& [theme, name] : {std::pair{ColourTheme::Light, QStringLiteral("light")},
                                               std::pair{ColourTheme::Dark, QStringLiteral("dark")}}) {
                 applyColourTheme(theme);
                 for (int i = 0; i < 20; ++i) {
                     QCoreApplication::processEvents();
                 }
                 m_window->viewport()->requestUpdate();
                 for (int i = 0; i < 20; ++i) {
                     QCoreApplication::processEvents();
                 }
                 if (QScreen* screen = m_window->screen()) {
                     screen->grabWindow(m_window->winId())
                         .save(QDir(m_outputDirectory)
                                   .filePath(QStringLiteral("viewport_filters_panel_%1.png").arg(name)));
                 }
             }
             applyColourTheme(ColourTheme::System);
             return checkPanelSizes();
         }});
}

// The panel at the sizes the layout checks use (layout_checks.cpp): every matcap thumbnail
// shows whole, the library without a scroll bar of its own, in a full-height window and a
// half-width one. A picture of each.
QString PbrSmokeTest::checkPanelSizes() {
    QDockWidget* dock = m_window->viewportFiltersDock();
    auto* list = dock->findChild<QListWidget*>();
    if (list == nullptr) {
        return QStringLiteral("the Viewport Filters panel has no matcap library");
    }
    const QSize savedSize = m_window->size();
    const bool savedMaximised = m_window->isMaximized();
    if (savedMaximised) {
        m_window->showNormal();
    }
    const auto settle = [] {
        for (int i = 0; i < 20; ++i) {
            QCoreApplication::processEvents();
        }
    };
    struct Target {
        int width;
        int height;
        const char* name;
    };
    const Target targets[] = {{1280, 690, "1920 x 1080 at 150 %"},
                              {640, 690, "half of 1920 x 1080 at 150 %"}};
    QString failure;
    for (const Target& target : targets) {
        const QSize frame = m_window->frameGeometry().size() - m_window->size();
        m_window->resize(QSize(target.width, target.height) - frame);
        settle();
        dock->raise();
        list->scrollToItem(list->item(0)); // the library itself never scrolls; the panel may
        settle();
        int whole = 0;
        for (int i = 0; i < list->count(); ++i) {
            whole += list->viewport()->rect().contains(list->visualItemRect(list->item(i))) ? 1 : 0;
        }
        m_log << QStringLiteral("panel at %1: %2 of %3 matcaps whole, library %4 x %5")
                     .arg(QString::fromLatin1(target.name))
                     .arg(whole)
                     .arg(list->count())
                     .arg(list->width())
                     .arg(list->height());
        if (failure.isEmpty() && (whole != list->count() || list->verticalScrollBar()->maximum() > 0)) {
            failure = QStringLiteral("at %1 only %2 of %3 matcaps show without scrolling")
                          .arg(QString::fromLatin1(target.name))
                          .arg(whole)
                          .arg(list->count());
        }
        if (QScreen* screen = m_window->screen()) {
            screen->grabWindow(m_window->winId())
                .save(QDir(m_outputDirectory)
                          .filePath(QStringLiteral("viewport_filters_panel_%1x%2.png")
                                        .arg(target.width)
                                        .arg(target.height)));
        }
    }
    m_window->resize(savedSize);
    if (savedMaximised) {
        m_window->showMaximized();
    }
    settle();
    return failure;
}

} // namespace cumadh::app
