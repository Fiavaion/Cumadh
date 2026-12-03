#include "app/smoke_nav.h"

#include "app/hotkeys.h"
#include "app/main_window.h"
#include "app/objects_dock.h"
#include "app/quick_command_checks.h"
#include "app/smoke_ui_checks.h"
#include "app/viewport/viewport_navigator.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/math/bounds.h"
#include "core/mesh/mesh.h"
#include "core/scene/scene.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
#include <QListWidget>
#include <QPointF>
#include <QSize>
#include <QWheelEvent>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

// Qt Test's input injection, exported by QtGui (declared in qtestkeyboard.h and
// qtestmouse.h). They feed QWindowSystemInterface synchronously, like the platform
// plugin does for hardware input. Qt Test itself is not a dependency of Cumadh.
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text = QString(),
                                    bool autorepeat = false, ushort count = 1);

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 120'000;
constexpr float kDegrees = 3.14159265359f / 180.0f;
constexpr double kChangedAtLeast = 0.005; // 0.5 % of pixels differ: "the picture changed"
constexpr double kRestoredAtMost = 0.001; // at most 0.1 % differ: "the same picture"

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

bool closeTo(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }
bool closeTo(Vec3 a, Vec3 b, float tolerance) { return length(a - b) <= tolerance; }

QString vec(Vec3 v) { return QStringLiteral("(%1, %2, %3)").arg(v.x).arg(v.y).arg(v.z); }

// Where a world point lands in a viewport of `size`, in pixels (top-left origin).
QPointF toPixel(const Camera& camera, Vec3 point, QSize size) {
    const float width = float(std::max(size.width(), 1));
    const float height = float(std::max(size.height(), 1));
    const Vec3 ndc = transformPoint(camera.viewProjection(width / height), point);
    return {(ndc.x + 1.0) * 0.5 * width, (ndc.y + 1.0) * 0.5 * height};
}

// Angle difference wrapped to [-pi, pi).
float angleDelta(float to, float from) {
    const float pi = 3.14159265359f;
    float d = to - from;
    d -= 2.0f * pi * std::floor((d + pi) / (2.0f * pi));
    return d;
}

} // namespace

NavigationSmokeTest::NavigationSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    connect(m_window->viewport(), &VulkanViewport::framePresented, this,
            &NavigationSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
}

void NavigationSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->activateWindow();
    m_window->viewport()->requestActivate();
    m_window->viewport()->requestUpdate();
}

QPointF NavigationSmokeTest::centre() const {
    const QSize size = m_window->viewport()->size();
    return {size.width() / 2.0, size.height() / 2.0};
}

void NavigationSmokeTest::drag(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, QPointF from,
                               QPointF to) {
    QWindow* window = m_window->viewport();
    const auto send = [&](QPointF at, Qt::MouseButtons state, Qt::MouseButton changed, QEvent::Type type) {
        qt_handleMouseEvent(window, at, window->mapToGlobal(at), state, changed, type, modifiers,
                            m_timestamp);
        m_timestamp += 20;
    };
    send(from, Qt::NoButton, Qt::NoButton, QEvent::MouseMove);
    send(from, button, button, QEvent::MouseButtonPress);
    constexpr int kSteps = 10; // several moves, as a real drag delivers
    for (int i = 1; i <= kSteps; ++i) {
        send(from + (to - from) * (static_cast<double>(i) / kSteps), button, Qt::NoButton, QEvent::MouseMove);
    }
    send(to, Qt::NoButton, button, QEvent::MouseButtonRelease);
}

void NavigationSmokeTest::click(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, QPointF at) {
    drag(button, modifiers, at, at);
}

void NavigationSmokeTest::wheel(int angleDelta, QPointF at) {
    // QWheelEvent has no Qt Test entry point in QtGui; deliver it to the window
    // directly (the navigator filters the window's events either way).
    QWindow* window = m_window->viewport();
    QWheelEvent event(at, window->mapToGlobal(at), QPoint(), QPoint(0, angleDelta), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(window, &event);
}

void NavigationSmokeTest::key(int keyCode, Qt::KeyboardModifiers modifiers) {
    // Keys go to the focus window, as the platform plugin sends them; the shortcut
    // map then matches the main window's actions.
    if (QWindow* focus = QGuiApplication::focusWindow()) {
        qt_handleKeyEvent(focus, QEvent::KeyPress, keyCode, modifiers);
        qt_handleKeyEvent(focus, QEvent::KeyRelease, keyCode, modifiers);
        return;
    }
    // Not active: shortcuts cannot fire. Trigger the action the key is bound to.
    const QKeySequence pressed(QKeyCombination(modifiers, static_cast<Qt::Key>(keyCode)));
    for (QAction* action : m_window->hotkeys()->actions()) {
        if (action->shortcut() == pressed) {
            ++m_directTriggers;
            action->trigger();
            return;
        }
    }
    m_log << QStringLiteral("no action is bound to %1").arg(pressed.toString(QKeySequence::PortableText));
}

void NavigationSmokeTest::buildSteps() {
    const auto unchangedExcept = [](const Camera& a, const Camera& b, bool focus, bool distance,
                                    bool angles) {
        QStringList problems;
        if (!focus && !closeTo(a.focus, b.focus, 1e-4f * std::max(1.0f, a.distance))) {
            problems << QStringLiteral("focus moved from %1 to %2").arg(vec(a.focus), vec(b.focus));
        }
        if (!distance && !closeTo(a.distance, b.distance, 1e-4f * a.distance)) {
            problems << QStringLiteral("distance changed from %1 to %2").arg(a.distance).arg(b.distance);
        }
        if (!angles && (!closeTo(a.yaw, b.yaw, 1e-4f) || !closeTo(a.pitch, b.pitch, 1e-4f))) {
            problems << QStringLiteral("orientation changed");
        }
        return problems.join(QStringLiteral("; "));
    };
    const NavigationSettings settings = m_window->navigator()->controller().settings();
    const auto meshBounds = [this] { return m_window->viewport()->visibleBounds(); };

    // Framing puts the focus and the tumble pivot at the centre (§2 "last framed").
    const auto framedOnMesh = [meshBounds](const Camera& after) {
        const Vec3 centre = meshBounds().center();
        if (!closeTo(after.focus, centre, 1e-3f)) {
            return QStringLiteral("focus %1 is not the mesh centre").arg(vec(after.focus));
        }
        return closeTo(after.pivot, centre, 1e-3f)
                   ? QString()
                   : QStringLiteral("pivot %1 is not the mesh centre").arg(vec(after.pivot));
    };

    m_steps.push_back({QStringLiteral("framed"), [] {},
                       [framedOnMesh](const Camera&, const Camera& after) { return framedOnMesh(after); },
                       Picture::Any});
    // §2: Alt+LMB tumble, 120 px right = 60 degrees at 0.5 degrees per pixel.
    m_steps.push_back(
        {QStringLiteral("tumble"),
         [this] { drag(Qt::LeftButton, Qt::AltModifier, centre(), centre() + QPointF(120, 0)); },
         [=](const Camera& before, const Camera& after) {
             const float expected = -120.0f * settings.tumbleDegreesPerPixel * kDegrees;
             if (!closeTo(angleDelta(after.yaw, before.yaw), expected, 1e-3f)) {
                 return QStringLiteral("yaw changed by %1 rad, expected %2")
                     .arg(angleDelta(after.yaw, before.yaw))
                     .arg(expected);
             }
             return unchangedExcept(before, after, false, false, true);
         }});
    // §2: Alt+MMB track: the focus moves in the view plane by pixels x world units per pixel.
    m_steps.push_back(
        {QStringLiteral("track"),
         [this] { drag(Qt::MiddleButton, Qt::AltModifier, centre(), centre() + QPointF(80, 40)); },
         [this, unchangedExcept](const Camera& before, const Camera& after) {
             const float perPixel = before.worldUnitsPerPixel(float(m_window->viewport()->height()));
             const Vec3 expected =
                 before.focus + before.right() * (-80 * perPixel) + before.up() * (40 * perPixel);
             if (!closeTo(after.focus, expected, perPixel * 0.5f)) {
                 return QStringLiteral("focus %1, expected %2").arg(vec(after.focus), vec(expected));
             }
             return unchangedExcept(before, after, true, false, false);
         }});
    // §2: Alt+RMB dolly, 100 px right = in by exp(-0.5).
    m_steps.push_back(
        {QStringLiteral("dolly"),
         [this] { drag(Qt::RightButton, Qt::AltModifier, centre(), centre() + QPointF(100, 0)); },
         [=](const Camera& before, const Camera& after) {
             const float expected = before.distance * std::exp(-100.0f * settings.dollyRatePerPixel);
             if (!closeTo(after.distance, expected, expected * 1e-3f)) {
                 return QStringLiteral("distance %1, expected %2").arg(after.distance).arg(expected);
             }
             return unchangedExcept(before, after, false, true, false);
         }});
    // §2: wheel forward one notch at the centre zooms in by the per-notch factor.
    m_steps.push_back(
        {QStringLiteral("wheel"), [this] { wheel(120, centre()); },
         [=](const Camera& before, const Camera& after) {
             const float expected = before.distance * settings.wheelZoomPerNotch;
             return closeTo(after.distance, expected, expected * 1e-3f)
                        ? QString()
                        : QStringLiteral("distance %1, expected %2").arg(after.distance).arg(expected);
         }});
    // TD-005: 60 notches out (0.9 per notch) took the model past the far plane framing set
    // (1000 radii); the far plane now moves out with the eye.
    m_steps.push_back({QStringLiteral("zoom-far-out"),
                       [this] {
                           for (int notch = 0; notch < 60; ++notch) {
                               wheel(-120, centre());
                           }
                       },
                       [meshBounds](const Camera&, const Camera& after) {
                           const float radius = meshBounds().radius();
                           return after.farClip > after.distance + radius
                                      ? QString()
                                      : QStringLiteral(
                                            "the model is beyond the far plane (distance %1, far %2)")
                                            .arg(after.distance)
                                            .arg(after.farClip);
                       }});
    // §2: A frames all.
    m_steps.push_back({QStringLiteral("frame-all"), [this] { key(Qt::Key_A, Qt::NoModifier); },
                       [framedOnMesh](const Camera&, const Camera& after) { return framedOnMesh(after); }});
    // §2: Alt+MMB click with "Tumble on object" puts the pivot on the surface. As in
    // Mudbox the view does not move: the camera and the rendered frame stay the same.
    m_steps.push_back({QStringLiteral("pivot"),
                       [this] {
                           m_window->navigator()->setTumbleOnObject(true);
                           const double h = m_window->viewport()->height();
                           m_pivotClick = centre() + QPointF(0.12 * h, -0.08 * h);
                           click(Qt::MiddleButton, Qt::AltModifier, m_pivotClick);
                       },
                       [meshBounds, unchangedExcept](const Camera& before, const Camera& after) {
                           const Aabb box = meshBounds();
                           const float radius = box.size().x * 0.5f;
                           const float fromCentre = length(after.pivot - box.center());
                           if (closeTo(after.pivot, before.pivot, 1e-4f)) {
                               return QStringLiteral("the pivot did not move");
                           }
                           if (!closeTo(fromCentre, radius, radius * 0.03f)) {
                               return QStringLiteral(
                                          "the pivot is %1 from the centre, not on the surface (radius %2)")
                                   .arg(fromCentre)
                                   .arg(radius);
                           }
                           if (after.projection != before.projection) {
                               return QStringLiteral("the click changed the projection");
                           }
                           return unchangedExcept(before, after, false, false, false);
                       },
                       Picture::Same});
    // §2: the next Alt+LMB tumble orbits about the picked point, which stays on the
    // pixel that was clicked and at the same distance from the eye.
    m_steps.push_back(
        {QStringLiteral("tumble-about-pivot"),
         [this] { drag(Qt::LeftButton, Qt::AltModifier, centre(), centre() + QPointF(100, 40)); },
         [this](const Camera& before, const Camera& after) {
             const QSize size = m_window->viewport()->size();
             const QPointF pixel = toPixel(after, after.pivot, size);
             const QPointF offBy = pixel - m_pivotClick;
             if (std::hypot(offBy.x(), offBy.y()) > 1.0) {
                 return QStringLiteral("the picked point moved from pixel (%1, %2) to (%3, %4)")
                     .arg(m_pivotClick.x())
                     .arg(m_pivotClick.y())
                     .arg(pixel.x())
                     .arg(pixel.y());
             }
             const float distanceBefore = length(before.pivot - before.eye());
             const float distanceAfter = length(after.pivot - after.eye());
             if (!closeTo(distanceAfter, distanceBefore, 1e-4f * distanceBefore)) {
                 return QStringLiteral("the eye-to-pivot distance changed from %1 to %2")
                     .arg(distanceBefore)
                     .arg(distanceAfter);
             }
             return after.pivot == before.pivot ? QString() : QStringLiteral("the tumble moved the pivot");
         }});
    // §2: numpad 1 = front orthographic.
    m_steps.push_back({QStringLiteral("front-ortho"), [this] { key(Qt::Key_1, Qt::KeypadModifier); },
                       [](const Camera&, const Camera& after) {
                           if (after.projection != ProjectionMode::Orthographic) {
                               return QStringLiteral("not orthographic");
                           }
                           return closeTo(after.forward(), Vec3{0, 0, -1}, 1e-4f)
                                      ? QString()
                                      : QStringLiteral("looks along %1, not -Z").arg(vec(after.forward()));
                       }});
    // §2: Space toggles back to perspective.
    m_steps.push_back({QStringLiteral("perspective"), [this] { key(Qt::Key_Space, Qt::NoModifier); },
                       [](const Camera&, const Camera& after) {
                           return after.projection == ProjectionMode::Perspective
                                      ? QString()
                                      : QStringLiteral("still orthographic");
                       }});
    // §2: Ctrl+1 stores bookmark 1, then a tumble moves away from it.
    m_steps.push_back({QStringLiteral("store-and-tumble"),
                       [this] {
                           key(Qt::Key_1, Qt::ControlModifier);
                           m_bookmarkedCamera = m_window->viewport()->camera();
                           m_bookmarkedFrame = m_previous;
                           drag(Qt::LeftButton, Qt::AltModifier, centre(), centre() + QPointF(-90, 60));
                       },
                       [this](const Camera&, const Camera&) {
                           return m_window->viewport()->bookmarks().isStored(1)
                                      ? QString()
                                      : QStringLiteral("bookmark 1 not stored");
                       }});
    // §2: 1 recalls bookmark 1: the same camera and the same picture as when stored.
    m_steps.push_back({QStringLiteral("recall"), [this] { key(Qt::Key_1, Qt::NoModifier); },
                       [this](const Camera&, const Camera& after) {
                           const Camera& stored = m_bookmarkedCamera;
                           return closeTo(after.focus, stored.focus, 1e-6f) && after.pivot == stored.pivot &&
                                          after.yaw == stored.yaw && after.pitch == stored.pitch &&
                                          after.distance == stored.distance
                                      ? QString()
                                      : QStringLiteral("the recalled camera differs from the stored one");
                       },
                       Picture::Restores});
    // §2: a preset scheme switches the chords: Blender tumbles with MMB, no modifier.
    m_steps.push_back({QStringLiteral("blender-scheme"),
                       [this] {
                           input::NavigationController& controller = m_window->navigator()->controller();
                           controller.setScheme(input::builtinSchemes()[2]);
                           drag(Qt::MiddleButton, Qt::NoModifier, centre(), centre() + QPointF(0, 60));
                           controller.setScheme(input::builtinSchemes()[0]);
                       },
                       [=](const Camera& before, const Camera& after) {
                           const float expected = -60.0f * settings.tumbleDegreesPerPixel * kDegrees;
                           return closeTo(angleDelta(after.pitch, before.pitch), expected, 1e-3f)
                                      ? QString()
                                      : QStringLiteral("Blender MMB drag did not tumble");
                       }});
    // §2: F frames the selection (the one object).
    m_steps.push_back({QStringLiteral("frame-selected"),
                       [this] {
                           drag(Qt::MiddleButton, Qt::AltModifier, centre(), centre() + QPointF(150, 0));
                           key(Qt::Key_F, Qt::NoModifier);
                       },
                       [framedOnMesh](const Camera&, const Camera& after) { return framedOnMesh(after); }});
    buildObjectSteps();
    // §2: editing the field of view in the Camera panel changes only the field of view.
    // The clip planes hold more digits than their boxes show, so writing the boxes
    // back would move them.
    m_steps.push_back(
        {QStringLiteral("fov-edit"),
         [this] {
             Camera& camera = m_window->viewport()->camera();
             camera.nearClip = 0.0123456f;
             camera.farClip = 12345.678f;
             m_window->viewport()->notifyCameraChanged(); // the panel shows the rounded values
             auto* fieldOfView = m_window->findChild<QDoubleSpinBox*>(QStringLiteral("camera.fieldOfView"));
             if (fieldOfView != nullptr) {
                 fieldOfView->setValue(55.0);
             }
         },
         [](const Camera&, const Camera& after) {
             if (!closeTo(after.fieldOfViewY, 55.0f * kDegrees, 1e-5f)) {
                 return QStringLiteral("the field of view is %1 rad, not 55 degrees").arg(after.fieldOfViewY);
             }
             return after.nearClip == 0.0123456f && after.farClip == 12345.678f
                        ? QString()
                        : QStringLiteral("editing the field of view changed the clip planes "
                                         "to %1 and %2")
                              .arg(after.nearClip)
                              .arg(after.farClip);
         },
         Picture::Any});
    buildPanelSteps();
    // Keyboard and accessibility checks on the real widgets (smoke_ui_checks.h).
    m_steps.push_back(
        {QStringLiteral("keyboard-ui"),
         [this] {
             m_uiFailures = runUiChecks(m_window, m_outputDirectory, m_uiNotes);
             // The quick popup and Find Command (quick_command_checks.h), last: Enter runs Reset Layout.
             m_uiFailures += runQuickCommandChecks(m_window, m_outputDirectory, m_uiNotes);
         },
         [this](const Camera&, const Camera&) { return m_uiFailures.join(QStringLiteral("; ")); },
         Picture::Any});
}

QPoint NavigationSmokeTest::imagePixel(const ReadbackImage& image, Vec3 point) const {
    const QSize size = m_window->viewport()->size();
    const QPointF logical = toPixel(m_window->viewport()->camera(), point, size);
    return {static_cast<int>(logical.x() * image.width / std::max(size.width(), 1)),
            static_cast<int>(logical.y() * image.height / std::max(size.height(), 1))};
}

// MUDBOX_PARITY §11 (several objects, visibility) with §2 framing and picking: a second
// copy of the sphere beside the first.
void NavigationSmokeTest::buildObjectSteps() {
    // True if `image` shows a mesh (not the background) at `pixel`; the grid and ground
    // are off in these steps, so anything else there is the background.
    const auto meshAt = [](const ReadbackImage& image, QPoint pixel) {
        if (pixel.x() < 0 || pixel.y() < 0 || pixel.x() >= image.width || pixel.y() >= image.height) {
            return false;
        }
        const render::Rgb8 c = image.at(pixel.x(), pixel.y());
        const render::Rgb8 bg = render::kBackgroundColor;
        return std::max({std::abs(c.r - bg.r), std::abs(c.g - bg.g), std::abs(c.b - bg.b)}) > 4;
    };
    const auto framedOn = [](const Camera& after, Vec3 centre) {
        return closeTo(after.focus, centre, 1e-3f)
                   ? QString()
                   : QStringLiteral("focus %1, expected %2").arg(vec(after.focus), vec(centre));
    };

    // Two objects: both drawn, and A frames both.
    m_steps.push_back(
        {QStringLiteral("two-objects"),
         [this] {
             VulkanViewport* viewport = m_window->viewport();
             render::DisplayOptions bare;
             bare.grid = false;
             bare.groundPlane = false;
             viewport->setDisplayOptions(bare);
             const SceneObject& sphere = viewport->scene()->objects.front();
             const Aabb box = boundsOf(sphere.mesh.active().positions);
             m_objectRadius = box.size().x * 0.5f;
             const Vec3 offset{box.size().x * 2.5f, 0.0f, 0.0f};
             auto scene = std::make_shared<Scene>();
             NameAllocator names;
             scene->objects.push_back(SceneObject{names.allocate("sphere"), sphere.mesh, true});
             Mesh copy = sphere.mesh.active();
             for (Vec3& p : copy.positions) {
                 p = p + offset;
             }
             scene->objects.push_back(SceneObject{names.allocate("sphere"), std::move(copy), true});
             m_objectCentres[0] = box.center();
             m_objectCentres[1] = box.center() + offset;
             QString error;
             if (!viewport->setScene(std::move(scene), &error)) {
                 m_log << error;
             }
             key(Qt::Key_A, Qt::NoModifier);
         },
         [this, framedOn](const Camera&, const Camera& after) {
             const QListWidget* list = m_window->objectsDock()->list();
             if (list->count() != 2 || list->item(1)->text() != QStringLiteral("sphere_02") ||
                 list->item(1)->checkState() != Qt::Checked) {
                 return QStringLiteral("the Objects panel does not list both objects as visible");
             }
             return framedOn(after, (m_objectCentres[0] + m_objectCentres[1]) * 0.5f);
         },
         Picture::Changes,
         [this, meshAt](const ReadbackImage& image) {
             for (const Vec3& centre : m_objectCentres) {
                 if (!meshAt(image, imagePixel(image, centre))) {
                     return QStringLiteral("an object is not drawn at %1").arg(vec(centre));
                 }
             }
             return QString();
         }});
    // Tumble on object picks whichever visible object is under the cursor.
    m_steps.push_back(
        {QStringLiteral("pivot-on-second-object"),
         [this] {
             const QSize size = m_window->viewport()->size();
             click(Qt::MiddleButton, Qt::AltModifier,
                   toPixel(m_window->viewport()->camera(), m_objectCentres[1], size));
         },
         [this](const Camera&, const Camera& after) {
             const float fromCentre = length(after.pivot - m_objectCentres[1]);
             return closeTo(fromCentre, m_objectRadius, m_objectRadius * 0.03f)
                        ? QString()
                        : QStringLiteral("the pivot %1 is not on the second object").arg(vec(after.pivot));
         },
         Picture::Same});
    // Space in the Objects panel hides the current object; A then frames only the other.
    m_steps.push_back(
        {QStringLiteral("hide-object"),
         [this] {
             m_window->objectsDock()->raise(); // behind the Layers tab its list takes no keys
             QListWidget* list = m_window->objectsDock()->list();
             list->setCurrentRow(1);
             QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
             QCoreApplication::sendEvent(list, &space);
             key(Qt::Key_A, Qt::NoModifier);
         },
         [this, framedOn](const Camera&, const Camera& after) {
             const Scene* scene = m_window->viewport()->scene();
             if (scene->objects[1].visible ||
                 m_window->objectsDock()->list()->item(1)->checkState() != Qt::Unchecked) {
                 return QStringLiteral("Space in the Objects panel did not hide the second object");
             }
             // The panel must keep Space from the viewport's Space hotkey (ortho toggle).
             QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
             override.ignore();
             QCoreApplication::sendEvent(m_window->objectsDock()->list(), &override);
             if (!override.isAccepted()) {
                 return QStringLiteral("the Objects panel lets the Space hotkey take Space");
             }
             return framedOn(after, m_objectCentres[0]);
         },
         Picture::Changes,
         [this, meshAt](const ReadbackImage& image) {
             if (!meshAt(image, imagePixel(image, m_objectCentres[0]))) {
                 return QStringLiteral("the visible object is not drawn");
             }
             return meshAt(image, imagePixel(image, m_objectCentres[1]))
                        ? QStringLiteral("the hidden object is still drawn")
                        : QString();
         }});
}

void NavigationSmokeTest::onFramePresented() {
    if (m_finished) {
        return;
    }
    if (!m_started) {
        if (++m_warmupFrames < kWarmupFrames || m_window->viewport()->scene() == nullptr) {
            m_window->viewport()->requestUpdate();
            return;
        }
        m_started = true;
        QTimer::singleShot(0, this, &NavigationSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && m_window->viewport()->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &NavigationSmokeTest::captureDone);
    }
}

void NavigationSmokeTest::runStep() {
    const Step& step = m_steps[m_step];
    VulkanViewport* viewport = m_window->viewport();
    m_before = viewport->camera();
    step.act();
    const QString failure = step.check(m_before, viewport->camera());
    if (!failure.isEmpty()) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': %2").arg(step.name, failure));
        return;
    }
    viewport->requestReadback();
    m_captureRequested = true;
    viewport->requestUpdate();
}

void NavigationSmokeTest::captureDone() {
    const Step& step = m_steps[m_step];
    const ReadbackImage image = m_window->viewport()->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }
    if (!m_outputDirectory.isEmpty()) {
        QImage png(image.width, image.height, QImage::Format_RGB888);
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const render::Rgb8 c = image.at(x, y);
                png.setPixel(x, y, qRgb(c.r, c.g, c.b));
            }
        }
        const QString path =
            QDir(m_outputDirectory)
                .filePath(
                    QStringLiteral("nav_%1_%2.png").arg(m_step, 2, 10, QLatin1Char('0')).arg(step.name));
        if (!png.save(path)) {
            spdlog::warn("Could not save {}", path.toStdString());
        }
    }
    const double changed = changedFraction(image.pixels, m_previous);
    m_log << QStringLiteral("%1 %2%").arg(step.name).arg(changed * 100.0, 0, 'f', 1);
    if (step.picture == Picture::Changes && changed < kChangedAtLeast) {
        finish(SmokeResult::WrongColour,
               QStringLiteral("FAIL, step '%1': the picture did not change (%2 % of pixels)")
                   .arg(step.name)
                   .arg(changed * 100.0, 0, 'f', 2));
        return;
    }
    if (step.picture == Picture::Same && changed > kRestoredAtMost) {
        finish(SmokeResult::WrongColour,
               QStringLiteral("FAIL, step '%1': the view moved (%2 % of pixels changed)")
                   .arg(step.name)
                   .arg(changed * 100.0, 0, 'f', 2));
        return;
    }
    if (step.picture == Picture::Restores) {
        const double differs = changedFraction(image.pixels, m_bookmarkedFrame);
        if (differs > kRestoredAtMost) {
            finish(SmokeResult::WrongColour,
                   QStringLiteral("FAIL, step '%1': %2 % of pixels differ from the bookmarked view")
                       .arg(step.name)
                       .arg(differs * 100.0, 0, 'f', 2));
            return;
        }
    }
    if (step.image) {
        if (const QString failure = step.image(image); !failure.isEmpty()) {
            finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': %2").arg(step.name, failure));
            return;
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
    finish(SmokeResult::Pass,
           QStringLiteral("PASS, %1 navigation steps; picture changed per step: %2; %3; keys %4")
               .arg(m_steps.size())
               .arg(m_log.join(QStringLiteral(", ")), m_uiNotes.join(QStringLiteral("; ")))
               .arg(m_directTriggers == 0
                        ? QStringLiteral("went through the shortcut map")
                        : QStringLiteral(
                              "triggered their bound actions directly (%1; the window was not active)")
                              .arg(m_directTriggers)));
}

void NavigationSmokeTest::finish(SmokeResult result, const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
