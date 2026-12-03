#include "app/smoke_stamps.h"

#include "app/alpha_shelf.h"
#include "app/brush_presets.h"
#include "app/check_box_checks.h"
#include "app/dock_panels.h"
#include "app/hotkeys.h"
#include "app/layer_controller.h"
#include "app/layers_dock.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/objects_dock.h"
#include "app/preferences/app_preferences.h"
#include "app/preset_dock.h"
#include "app/properties/collapsible_section.h"
#include "app/properties/stamp_section.h"
#include "app/properties/stencil_section.h"
#include "app/properties_dock.h"
#include "app/qt_paths.h"
#include "app/stamp_dock.h"
#include "app/stencil_controller.h"
#include "app/stencil_dock.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/image/image.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "io/image/image_io.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QInputDialog>
#include <QKeyEvent>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QToolButton>
#include <QWindow>

#include <qpa/qwindowsysteminterface.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <optional>
#include <string>

// Qt Test's input injection, exported by QtGui (as smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text = QString(),
                                    bool autorepeat = false, ushort count = 1);

namespace cumadh::app {
namespace {

constexpr int kTimeoutMs = 240'000;
constexpr double kChangedAtLeast = 0.005; // 0.5 % of pixels differ: "the picture changed"
constexpr double kSameAtMost = 0.001;     // at most 0.1 % differ: "the same picture"
constexpr int kMinimumRows = 4;
constexpr float kVisibleMove = 1e-4f; // the sphere's radius is 1; a stroke moves it by about 1e-2

void pump(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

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

// Answers the next modal dialog: types `text` into an input dialog, presses Yes or OK.
void answerNextDialog(const QString& text) {
    QTimer::singleShot(200, [text] {
        QWidget* modal = QApplication::activeModalWidget();
        if (auto* input = qobject_cast<QInputDialog*>(modal)) {
            input->setTextValue(text);
            input->accept();
        } else if (auto* box = qobject_cast<QMessageBox*>(modal)) {
            box->button(QMessageBox::Yes)->click(); // the static question() returns the clicked button
        }
    });
}

bool sameBits(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0;
}

void sendKey(QWidget* target, int key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &release);
}

QStringList rowNames(const QListWidget* list) {
    QStringList names;
    for (int i = 0; i < list->count(); ++i) {
        names << list->item(i)->text();
    }
    return names;
}

} // namespace

StampsSmokeTest::StampsSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    m_scratch =
        QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
            .filePath(QStringLiteral("cumadh-smoke-stamps-%1").arg(QCoreApplication::applicationPid()));
}

void StampsSmokeTest::start() {
    QTimer::singleShot(kTimeoutMs, this, [this] {
        m_failures << QStringLiteral("timed out");
        finish();
    });
    QTimer::singleShot(0, this, &StampsSmokeTest::run);
}

void StampsSmokeTest::check(bool ok, const QString& what) {
    if (!ok) {
        m_failures << what;
    }
}

void StampsSmokeTest::run() {
    check(waitFrames(3, 30'000), QStringLiteral("no frames at start"));
    if (m_failures.isEmpty() && load()) {
        checkDocks();
        checkLibraries();
        checkKeyboardSelection();
        checkStencilDrag();
        checkOverlay();
        checkStrokes();
        checkPresets();
        checkCheckBoxes();
        checkSizes();
    }
    finish();
}

void StampsSmokeTest::finish() {
    static bool finished = false;
    if (finished) {
        return;
    }
    finished = true;
    QDir(m_scratch).removeRecursively();
    const int validation = validationErrorCount();
    check(validation == 0, QStringLiteral("%1 Vulkan validation errors").arg(validation));
    const bool pass = m_failures.isEmpty();
    const QString message =
        (pass ? QStringLiteral("PASS; ")
              : QStringLiteral("FAIL: ") + m_failures.join(QStringLiteral("; ")) + QStringLiteral("; ")) +
        m_notes.join(QStringLiteral("; "));
    const SmokeResult result = pass              ? SmokeResult::Pass
                               : validation != 0 ? SmokeResult::ValidationErrors
                                                 : SmokeResult::BrokenPromise;
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

bool StampsSmokeTest::waitFrames(int frames, int timeoutMs) {
    VulkanViewport* viewport = m_window->viewport();
    const int target = viewport->framesPresented() + frames;
    QElapsedTimer timer;
    timer.start();
    while (viewport->framesPresented() < target && timer.elapsed() < timeoutMs) {
        viewport->requestUpdate();
        pump(5);
    }
    return viewport->framesPresented() >= target;
}

std::vector<render::Rgb8> StampsSmokeTest::frame(const QString& name) {
    VulkanViewport* viewport = m_window->viewport();
    waitFrames(2, 10'000); // what was asked for so far is drawn
    viewport->requestReadback();
    QElapsedTimer timer;
    timer.start();
    while (!viewport->readbackRecorded() && timer.elapsed() < 10'000) {
        viewport->requestUpdate();
        pump(5);
    }
    ReadbackImage image = viewport->takeReadback();
    check(image.error.isEmpty() && !image.pixels.empty(), QStringLiteral("no readback of %1").arg(name));
    if (!m_outputDirectory.isEmpty() && !image.pixels.empty()) {
        QImage picture(image.width, image.height, QImage::Format_RGB888);
        for (int y = 0; y < image.height; ++y) {
            std::memcpy(picture.scanLine(y), &image.pixels[static_cast<std::size_t>(y) * image.width],
                        static_cast<std::size_t>(image.width) * 3);
        }
        picture.save(QDir(m_outputDirectory).filePath(QStringLiteral("stamps_%1.png").arg(name)));
    }
    return std::move(image.pixels);
}

// A 96-quad sphere at level 2, framed, without grid; the user's folders emptied.
bool StampsSmokeTest::load() {
    const QDir config(configDirectory());
    for (const QString& folder :
         {QStringLiteral("stamps"), QStringLiteral("stencils"), QStringLiteral("brushes")}) {
        QDir(config.filePath(folder)).removeRecursively();
    }
    m_window->stamps()->reload();
    m_window->stencils()->reload();
    m_window->brushPresets()->load(nullptr);
    QDir().mkpath(m_scratch);

    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"sphere", makeQuadSphere(4), true});
    MultiresMesh& mesh = scene->objects.front().mesh;
    for (int k = 0; k < 2; ++k) {
        if (mesh.addLevel().status != AddLevelStatus::Added) {
            check(false, QStringLiteral("a level could not be added"));
            return false;
        }
    }
    QString error;
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->setScene(scene, &error)) {
        check(false, QStringLiteral("the scene was not shown: %1").arg(error));
        return false;
    }
    render::DisplayOptions options = viewport->displayOptions();
    options.grid = false;
    options.groundPlane = false;
    viewport->setDisplayOptions(options);
    viewport->frameAll();
    m_window->strokes()->setBrush(sculpt::BrushKind::Sculpt);
    m_window->strokes()->setSize(60.0f);
    return waitFrames(2, 10'000);
}

void StampsSmokeTest::checkDocks() {
    const auto together = [this](QDockWidget* a, QDockWidget* b) {
        return m_window->tabifiedDockWidgets(a).contains(b);
    };
    // The Sculpting layout (layout_presets.h): Layers, Paint Layers and Objects in the right
    // column with Layers in front (Camera, closed, opens there); Stamps, Stencils and Brush Presets in the
    // tool tray under the viewport, with Sculpt Tools in front.
    QDockWidget* objects = m_window->findChild<QDockWidget*>(QStringLiteral("dock.objects"));
    QDockWidget* camera = m_window->findChild<QDockWidget*>(QStringLiteral("dock.camera"));
    QDockWidget* tools = m_window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"));
    QDockWidget* layers = m_window->layersDock();
    check(objects != nullptr && camera != nullptr && tools != nullptr,
          QStringLiteral("the Objects, Camera or Sculpt Tools panel is missing"));
    if (objects != nullptr && camera != nullptr) {
        // Camera is closed: it opens in the right column, beside Layers.
        check(
            together(layers, objects) && m_window->dockWidgetArea(camera) == Qt::RightDockWidgetArea,
            QStringLiteral("Objects and Layers are not one tab group, or Camera is not in the right column"));
    }
    check(layers->isVisible() && !layers->visibleRegion().isEmpty(),
          QStringLiteral("Layers is not in front"));
    check(together(m_window->stampDock(), m_window->stencilDock()) &&
              together(m_window->stampDock(), m_window->presetDock()) &&
              (tools == nullptr || together(m_window->stampDock(), tools)),
          QStringLiteral("Stamps, Stencils, Brush Presets and Sculpt Tools are not one tab group"));
    check(tools != nullptr && !tools->visibleRegion().isEmpty(),
          QStringLiteral("Sculpt Tools is not in front"));
    check(m_window->dockWidgetArea(m_window->stampDock()) == Qt::BottomDockWidgetArea &&
              m_window->dockWidgetArea(layers) == Qt::RightDockWidgetArea,
          QStringLiteral("the tab groups are not in the tool tray and the right column"));
}

void StampsSmokeTest::checkLibraries() {
    struct Shelf {
        AlphaShelf* shelf;
        QListWidget* list;
        QString folder;
    };
    const QDir assets(defaultAssetsDirectory());
    for (const Shelf& s :
         {Shelf{m_window->stamps(), m_window->stampDock()->list(), QStringLiteral("stamps")},
          Shelf{m_window->stencils(), m_window->stencilDock()->list(), QStringLiteral("stencils")}}) {
        std::string error;
        const std::optional<sculpt::AlphaLibrary> library =
            sculpt::loadAlphaFolder(toPath(assets.filePath(s.folder)), s.shelf->kind(), error);
        check(library.has_value(), QStringLiteral("%1: %2").arg(s.folder, QString::fromStdString(error)));
        if (!library) {
            continue;
        }
        QStringList expected;
        for (const sculpt::AlphaEntry& entry : library->entries) {
            expected << QString::fromStdString(entry.name);
        }
        const QStringList shown = rowNames(s.list).mid(1); // after "None"
        check(shown == expected,
              QStringLiteral("the %1 panel lists %2, not the library's %3")
                  .arg(s.folder, shown.join(QLatin1Char(',')), expected.join(QLatin1Char(','))));
        int thumbnails = 0;
        for (const AlphaShelf::Item& item : s.shelf->items()) {
            thumbnails += !item.thumbnail.isNull() && item.image != nullptr ? 1 : 0;
        }
        check(thumbnails == static_cast<int>(expected.size()),
              QStringLiteral("%1: %2 of %3 images decoded with thumbnails")
                  .arg(s.folder)
                  .arg(thumbnails)
                  .arg(expected.size()));
        check(s.shelf->warnings().isEmpty(),
              QStringLiteral("%1 warnings: %2").arg(s.folder, s.shelf->warnings().join(QLatin1Char(' '))));
        m_notes << QStringLiteral("%1 panel: %2 images").arg(s.folder).arg(thumbnails);
    }
}

void StampsSmokeTest::checkKeyboardSelection() {
    StrokeController* strokes = m_window->strokes();
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    QListWidget* stamps = m_window->stampDock()->list();
    m_window->stampDock()->raise();
    stamps->setFocus(Qt::OtherFocusReason);
    check(stamps->currentRow() == 0, QStringLiteral("Sculpt's stamp row is not None"));
    sendKey(stamps, Qt::Key_Down);
    const sculpt::StampOptions& stamp = strokes->preset(sculpt::BrushKind::Sculpt).stamp;
    check(stamp.enabled && QString::fromStdString(stamp.image) == stamps->item(1)->text(),
          QStringLiteral("Down in the Stamps list did not give the brush the first stamp"));
    // The Properties panel's Stamp button names the stamp chosen, and pressing it brings the
    // Stamps panel to the front with the focus in its list (MainWindow::chooseAlpha).
    QToolButton* stampButton = m_window->propertiesDock()->stamp()->stampButton();
    check(stampButton->text() == stamps->item(1)->text() && !stampButton->icon().isNull(),
          QStringLiteral("the Properties Stamp button shows '%1', not the chosen stamp '%2' and its picture")
              .arg(stampButton->text(), stamps->item(1)->text()));
    m_window->stencilDock()->raise();
    pump(50);
    stampButton->click();
    pump(50);
    check(panelOnScreen(m_window->stampDock()) && QApplication::focusWidget() == stamps,
          QStringLiteral("the Properties Stamp button did not bring the Stamps list to the front, focused"));
    sendKey(stamps, Qt::Key_Down);
    check(QString::fromStdString(strokes->preset(sculpt::BrushKind::Sculpt).stamp.image) ==
              stamps->item(2)->text(),
          QStringLiteral("Down again did not choose the second stamp"));
    sendKey(stamps, Qt::Key_Home);
    check(!strokes->preset(sculpt::BrushKind::Sculpt).stamp.enabled,
          QStringLiteral("Home (None) did not turn the brush's stamp off"));
    // The list follows the brush: Repeat's default stamp is shown when Repeat is chosen.
    strokes->setBrush(sculpt::BrushKind::Repeat);
    check(stamps->currentItem()->text() == QStringLiteral("Crater"),
          QStringLiteral("the Stamps list does not show the Repeat brush's stamp"));
    strokes->setBrush(sculpt::BrushKind::Sculpt);

    QListWidget* stencils = m_window->stencilDock()->list();
    m_window->propertiesDock()->stencil()->stencilButton()->click();
    pump(50);
    check(panelOnScreen(m_window->stencilDock()) && QApplication::focusWidget() == stencils,
          QStringLiteral(
              "the Properties Stencil button did not bring the Stencils list to the front, focused"));
    stencils->setFocus(Qt::OtherFocusReason);
    sendKey(stencils, Qt::Key_Down);
    StencilController* stencil = m_window->stencil();
    check(stencil->hasStencil() && stencil->name() == stencils->item(1)->text(),
          QStringLiteral("Down in the Stencils list did not choose the first stencil"));
    sendKey(stencils, Qt::Key_Home);
    check(!stencil->hasStencil(), QStringLiteral("Home (None) did not remove the stencil"));
    m_window->stampDock()->raise();
}

void StampsSmokeTest::pressKey(int key) {
    // To the focus window, as the platform sends keys; shortcuts need an active window.
    if (QWindow* focus = QGuiApplication::focusWindow()) {
        qt_handleKeyEvent(focus, QEvent::KeyPress, key, Qt::NoModifier);
        return;
    }
    const QKeySequence pressed(static_cast<Qt::Key>(key));
    for (QAction* action : m_window->hotkeys()->actions()) {
        if (action->shortcut() == pressed) {
            action->trigger();
            m_notes << QStringLiteral("window not active: %1 triggered directly").arg(action->objectName());
            return;
        }
    }
    check(false, QStringLiteral("no action is bound to %1").arg(pressed.toString()));
}

void StampsSmokeTest::releaseKey(int key) {
    if (QWindow* focus = QGuiApplication::focusWindow()) {
        qt_handleKeyEvent(focus, QEvent::KeyRelease, key, Qt::NoModifier);
        return;
    }
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QCoreApplication::sendEvent(m_window->viewport(), &release);
}

void StampsSmokeTest::mouseDrag(Qt::MouseButton button, Vec2 from, Vec2 to) {
    QWindow* viewport = m_window->viewport();
    const auto send = [&](Vec2 at, Qt::MouseButtons state, Qt::MouseButton changed, QEvent::Type type) {
        const QPointF point(at.x, at.y);
        qt_handleMouseEvent(viewport, point, viewport->mapToGlobal(point), state, changed, type,
                            Qt::NoModifier, m_timestamp);
        QWindowSystemInterface::flushWindowSystemEvents();
        m_timestamp += 5;
    };
    send(from, Qt::NoButton, Qt::NoButton, QEvent::MouseMove);
    send(from, button, button, QEvent::MouseButtonPress);
    constexpr int kSteps = 8;
    for (int i = 1; i <= kSteps; ++i) {
        send(from + (to - from) * (static_cast<float>(i) / kSteps), button, Qt::NoButton, QEvent::MouseMove);
    }
    send(to, Qt::NoButton, button, QEvent::MouseButtonRelease);
}

void StampsSmokeTest::checkStencilDrag() {
    HotkeyManager* hotkeys = m_window->hotkeys();
    QAction* transform = hotkeys->action(QStringLiteral("stencil.transform"));
    QAction* show = hotkeys->action(QStringLiteral("stencil.show"));
    check(transform != nullptr && transform->shortcut() == QKeySequence(QStringLiteral("S")),
          QStringLiteral("Transform Stencil is not in the hotkey table with S"));
    check(show != nullptr && show->shortcut() == QKeySequence(QStringLiteral("Q")),
          QStringLiteral("Show Stencil is not in the hotkey table with Q"));
    StencilController* stencil = m_window->stencil();
    check(stencil->choose(QStringLiteral("Noise")), QStringLiteral("the Noise stencil cannot be chosen"));
    stencil->setVisible(true);
    m_window->activateWindow();
    m_window->viewport()->requestActivate();
    pump(100);

    const std::vector<Vec3> before = m_window->viewport()->scene()->objects.front().mesh.active().positions;
    const Camera camera = m_window->viewport()->camera();
    const sculpt::StencilPlacement start = stencil->placement();
    const Vec2 from{200.0f, 200.0f};
    pressKey(Qt::Key_S);
    check(stencil->transformArmed(), QStringLiteral("S did not arm the stencil drag"));
    mouseDrag(Qt::LeftButton, from, from + Vec2{40.0f, 20.0f});
    const sculpt::StencilPlacement moved = stencil->placement();
    check(std::fabs(moved.centre.x - start.centre.x - 40.0f) < 0.01f &&
              std::fabs(moved.centre.y - start.centre.y - 20.0f) < 0.01f,
          QStringLiteral("S+left drag moved the stencil by (%1, %2), not (40, 20)")
              .arg(moved.centre.x - start.centre.x)
              .arg(moved.centre.y - start.centre.y));
    mouseDrag(Qt::MiddleButton, from, from + Vec2{60.0f, 0.0f});
    const sculpt::StencilPlacement turned = stencil->placement();
    check(std::fabs(turned.angle - (moved.angle + 60.0f * sculpt::kStencilDegreesPerPixel)) < 0.01f,
          QStringLiteral("S+middle drag turned the stencil to %1 degrees").arg(turned.angle));
    mouseDrag(Qt::RightButton, from, from + Vec2{sculpt::kStencilPixelsPerDoubling, 0.0f});
    const sculpt::StencilPlacement scaled = stencil->placement();
    check(std::fabs(scaled.scale / turned.scale - 2.0f) < 0.001f,
          QStringLiteral("S+right drag scaled the stencil by %1, not 2").arg(scaled.scale / turned.scale));
    releaseKey(Qt::Key_S);
    check(!stencil->transformArmed(), QStringLiteral("releasing S did not disarm the stencil drag"));
    m_window->strokes()->waitForStrokes();
    check(sameBits(before, m_window->viewport()->scene()->objects.front().mesh.active().positions),
          QStringLiteral("a stencil drag sculpted the mesh"));
    const Camera after = m_window->viewport()->camera();
    check(after.yaw == camera.yaw && after.pitch == camera.pitch && after.distance == camera.distance,
          QStringLiteral("a stencil drag moved the camera"));
    m_notes << QStringLiteral("stencil drag: moved (40, 20), turned %1 degrees, scaled x%2")
                   .arg(turned.angle - moved.angle)
                   .arg(scaled.scale / turned.scale, 0, 'f', 3);
    checkStencilKeyboard(scaled);
    stencil->fitToView();
}

// WCAG 2.5.7 and PRD §5 (all commands by keyboard): the Properties panel's Stencil section's
// Position X/Y, Angle and Scale boxes show the placement the drags left, and the arrow keys in
// them move, turn and scale the stencil by their steps.
void StampsSmokeTest::checkStencilKeyboard(const sculpt::StencilPlacement& dragged) {
    StencilController* stencil = m_window->stencil();
    PropertiesDock* properties = m_window->propertiesDock();
    CollapsibleSection* section = properties->section(PropertiesDock::Section::Stencil);
    const bool expanded = section->isExpanded();
    properties->show();
    section->setExpanded(true); // collapsed by default
    pump(50);
    StencilSection* dock = properties->stencil();
    struct Field {
        QDoubleSpinBox* box;
        double shown;     // what the box must show now
        double tolerance; // its rounding
        double step;      // one Up arrow
        std::function<double(const sculpt::StencilPlacement&)> read;
    };
    const Field fields[] = {
        {dock->xBox(), dragged.centre.x, 0.5, 10.0, [](const auto& p) { return double(p.centre.x); }},
        {dock->yBox(), dragged.centre.y, 0.5, 10.0, [](const auto& p) { return double(p.centre.y); }},
        {dock->angleBox(), dragged.angle, 0.05, 5.0, [](const auto& p) { return double(p.angle); }},
        {dock->scaleBox(), dragged.scale * 100.0, 0.05, 5.0, [](const auto& p) { return p.scale * 100.0; }},
    };
    QStringList moved;
    for (const Field& field : fields) {
        const QString name = field.box->accessibleName();
        // At most half the box's last decimal off, with a hair for doubles: 231.25 shows as 231.3.
        check(std::fabs(field.box->value() - field.shown) <= field.tolerance + 1e-6,
              QStringLiteral("%1 shows %2 after the drags, not %3")
                  .arg(name)
                  .arg(field.box->value())
                  .arg(field.shown));
        field.box->setFocus(Qt::TabFocusReason);
        const double before = field.box->value();
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
        QCoreApplication::sendEvent(field.box, &press);
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_Up, Qt::NoModifier);
        QCoreApplication::sendEvent(field.box, &release);
        pump(10);
        const double now = field.read(stencil->placement());
        check(field.box->isEnabled() && std::fabs(now - (before + field.step)) <= 1e-3,
              QStringLiteral("Up in %1 left the stencil at %2, not %3")
                  .arg(name)
                  .arg(now)
                  .arg(before + field.step));
        moved << QStringLiteral("%1 %2 -> %3").arg(name).arg(before).arg(now);
    }
    m_notes << QStringLiteral("stencil keyboard: %1").arg(moved.join(QStringLiteral(", ")));
    section->setExpanded(expanded);
    // The keys of the next steps go to the viewport again, with Stamps in front as before.
    m_window->stampDock()->raise();
    m_window->activateWindow();
    m_window->viewport()->requestActivate();
    pump(100);
}

void StampsSmokeTest::checkOverlay() {
    StencilController* stencil = m_window->stencil();
    stencil->choose(QString());
    const std::vector<render::Rgb8> none = frame(QStringLiteral("no-stencil"));
    stencil->choose(QStringLiteral("Scales"));
    stencil->setVisible(true);
    const std::vector<render::Rgb8> shown = frame(QStringLiteral("stencil-shown"));
    pressKey(Qt::Key_Q); // Show Stencil off
    releaseKey(Qt::Key_Q);
    check(!stencil->visible(), QStringLiteral("Q did not hide the stencil"));
    const std::vector<render::Rgb8> hidden = frame(QStringLiteral("stencil-hidden"));
    const double drawn = changedFraction(none, shown);
    const double gone = changedFraction(none, hidden);
    check(drawn >= kChangedAtLeast,
          QStringLiteral("the stencil is not drawn (%1 of pixels changed)").arg(drawn));
    check(gone <= kSameAtMost,
          QStringLiteral("the hidden stencil is still drawn (%1 of pixels differ)").arg(gone));
    m_notes << QStringLiteral("overlay: %1 % of pixels changed when shown, %2 % differ hidden")
                   .arg(drawn * 100.0, 0, 'f', 1)
                   .arg(gone * 100.0, 0, 'f', 2);
    stencil->setVisible(true);
    stencil->choose(QString());
}

bool StampsSmokeTest::strokeMoves() {
    const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
    const std::vector<Vec3> before = mesh.active().positions;
    QWindow* viewport = m_window->viewport();
    const Vec2 centre{static_cast<float>(viewport->width()) / 2.0f,
                      static_cast<float>(viewport->height()) / 2.0f};
    mouseDrag(Qt::LeftButton, centre - Vec2{50.0f, 0.0f}, centre + Vec2{50.0f, 10.0f});
    m_window->strokes()->waitForStrokes();
    // A stroke of zero weights still writes its positions back through the level's
    // offsets, which may round in the last bit: "moved" means by a visible amount.
    float largest = 0.0f;
    const std::vector<Vec3>& after = mesh.active().positions;
    for (std::size_t v = 0; v < before.size() && v < after.size(); ++v) {
        largest = std::fmax(largest, length(after[v] - before[v]));
    }
    m_notes << QStringLiteral("stroke: largest move %1").arg(largest);
    return largest > kVisibleMove;
}

void StampsSmokeTest::checkStrokes() {
    // A 16-bit TIFF stamp and a float EXR stencil (io/image, ADR-015), all black: the
    // formats MUDBOX_PARITY §5 names beside PNG, read end to end.
    const QString stampFile = QDir(m_scratch).filePath(QStringLiteral("smoke_black.tif"));
    const QString stencilFile = QDir(m_scratch).filePath(QStringLiteral("smoke_black_stencil.exr"));
    std::string imageError;
    const std::optional<Image> words = Image::create(32, 32, 1, PixelType::UInt16, imageError);
    const std::optional<Image> floats = Image::create(32, 32, 1, PixelType::Float32, imageError);
    check(words && floats && io::writeImage(toPath(stampFile), *words).empty() &&
              io::writeImage(toPath(stencilFile), *floats).empty(),
          QStringLiteral("the test images were not written"));
    QString error;
    const QStringList stamps = m_window->stamps()->addUserImages({stampFile}, &error);
    check(stamps == QStringList{QStringLiteral("smoke_black")},
          QStringLiteral("the user stamp was not added: %1").arg(error));
    check(
        QFileInfo::exists(QDir(m_window->stamps()->userFolder()).filePath(QStringLiteral("smoke_black.tif"))),
        QStringLiteral("the user stamp is not in the user folder"));
    m_window->stencils()->addUserImages({stencilFile}, &error);
    // The same image again (a copy under another name, and a default stamp such as rocks.png):
    // said to be there already, not listed twice (QA 2026-10).
    AlphaShelf* shelf = m_window->stamps();
    const std::size_t listed = shelf->items().size();
    const QString copy = QDir(m_scratch).filePath(QStringLiteral("smoke_black_copy.tif"));
    QFile::copy(stampFile, copy);
    const QString builtin = shelf->items().empty() ? QString() : shelf->items().front().path;
    for (const QString& again : {copy, builtin}) {
        const QStringList added = shelf->addUserImages({again}, &error);
        check(added.isEmpty() && shelf->items().size() == listed && error.contains(QStringLiteral("already")),
              QStringLiteral("adding %1 again listed it twice or did not say so: %2")
                  .arg(QFileInfo(again).fileName(), error));
    }

    StrokeController* strokes = m_window->strokes();
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    QListWidget* list = m_window->stampDock()->list();
    const QList<QListWidgetItem*> found = list->findItems(QStringLiteral("smoke_black"), Qt::MatchExactly);
    check(found.size() == 1, QStringLiteral("the user stamp is not listed"));
    if (found.size() == 1) {
        list->setCurrentItem(found.front());
    }
    sculpt::StampOptions stamp = strokes->preset(sculpt::BrushKind::Sculpt).stamp;
    stamp.scale = 3.0f; // the black square covers the whole dab
    strokes->setStamp(stamp);
    check(!strokeMoves(), QStringLiteral("a stroke with a black stamp moved the surface"));
    list->setCurrentRow(0); // None
    check(strokeMoves(), QStringLiteral("a stroke without a stamp did not move the surface"));

    StencilController* stencil = m_window->stencil();
    check(stencil->choose(QStringLiteral("smoke_black_stencil")),
          QStringLiteral("the user stencil cannot be chosen"));
    stencil->setTile(true); // black everywhere on screen
    stencil->setVisible(true);
    const sculpt::StrokeStencil used = stencil->strokeStencil();
    m_notes << QStringLiteral("black stencil for strokes: %1, opacity %2, tile %3, %4 x %5")
                   .arg(used.active() ? QStringLiteral("active") : QStringLiteral("inactive"))
                   .arg(used.options.opacity)
                   .arg(used.options.tile)
                   .arg(used.image ? used.image->width() : 0)
                   .arg(used.image ? used.image->height() : 0);
    check(!strokeMoves(), QStringLiteral("a stroke through a black stencil moved the surface"));
    stencil->setVisible(false);
    check(strokeMoves(), QStringLiteral("a hidden stencil still held a stroke back"));
    stencil->setVisible(true);
    stencil->setTile(false);
    stencil->choose(QString());
}

void StampsSmokeTest::checkPresets() {
    StrokeController* strokes = m_window->strokes();
    PresetDock* dock = m_window->presetDock();
    BrushPresets* presets = m_window->brushPresets();
    dock->raise();
    strokes->setBrush(sculpt::BrushKind::Wax);
    strokes->setSize(33.0f);
    sculpt::StampOptions stamp;
    stamp.enabled = true;
    stamp.image = "Crater";
    stamp.angle = 45.0f;
    strokes->setStamp(stamp);
    const sculpt::BrushPreset saved = strokes->preset(sculpt::BrushKind::Wax);

    answerNextDialog(QStringLiteral("Smoke Wax"));
    dock->findChild<QPushButton*>(QStringLiteral("presets.save"))->click();
    check(dock->currentName() == QStringLiteral("Smoke Wax"),
          QStringLiteral("the saved preset is not the current row"));
    const QString file = QDir(BrushPresets::defaultFolder()).filePath(QStringLiteral("smoke_wax.json"));
    check(QFileInfo::exists(file), QStringLiteral("the saved preset has no file in the user library"));

    strokes->setBrush(sculpt::BrushKind::Sculpt);
    strokes->setStamp(sculpt::StampOptions{});
    dock->list()->setFocus(Qt::OtherFocusReason);
    sendKey(dock->list(), Qt::Key_Return); // loads the current row
    sculpt::BrushPreset loaded = strokes->preset(sculpt::BrushKind::Wax);
    check(strokes->brush() == sculpt::BrushKind::Wax,
          QStringLiteral("loading the preset did not choose Wax"));
    loaded.name = saved.name; // the preset's name is its own; the settings must be equal
    check(loaded == saved, QStringLiteral("the loaded preset differs from the saved brush"));

    BrushPresets fresh(BrushPresets::defaultFolder(), nullptr);
    check(fresh.load(nullptr) && fresh.find(QStringLiteral("Smoke Wax")) != nullptr,
          QStringLiteral("a fresh read of the user library lacks the saved preset"));
    if (const sculpt::BrushPreset* reread = fresh.find(QStringLiteral("Smoke Wax"))) {
        sculpt::BrushPreset expected = saved;
        expected.name = "Smoke Wax";
        check(*reread == expected, QStringLiteral("the preset read back from disk differs"));
    }

    // Export a default preset, import it: it comes back under a free name.
    const QString exported = QDir(m_scratch).filePath(QStringLiteral("flatten.json"));
    QString error;
    check(presets->exportPreset(QStringLiteral("Flatten"), exported, &error),
          QStringLiteral("export: %1").arg(error));
    const std::optional<QString> imported = presets->importPreset(exported, &error);
    check(imported == QStringLiteral("Flatten_02"),
          QStringLiteral("import gave %1").arg(imported.value_or(error)));

    // Delete (the panel asks first) both, files included.
    for (const QString& name : {QStringLiteral("Smoke Wax"), QStringLiteral("Flatten_02")}) {
        const QList<QListWidgetItem*> rows = dock->list()->findItems(name, Qt::MatchStartsWith);
        if (!rows.isEmpty()) {
            dock->list()->setCurrentItem(rows.front());
        }
        answerNextDialog(QString());
        dock->findChild<QPushButton*>(QStringLiteral("presets.delete"))->click();
        check(presets->find(name) == nullptr, QStringLiteral("%1 was not deleted").arg(name));
    }
    check(!QFileInfo::exists(file), QStringLiteral("the deleted preset's file is still there"));
    check(presets->user().presets.empty(), QStringLiteral("user presets are left over"));
    strokes->applyPreset(sculpt::defaultBrushPreset(sculpt::BrushKind::Wax));
    strokes->setBrush(sculpt::BrushKind::Sculpt);
}

void StampsSmokeTest::checkCheckBoxes() {
    QString note;
    QListWidget* objects = m_window->objectsDock()->list();
    m_window->findChild<QDockWidget*>(QStringLiteral("dock.objects"))->raise();
    objects->setCurrentRow(0);
    pump(50);
    QString failure = checkSelectedCheckBoxes(objects, QStringLiteral("objects"), m_outputDirectory, note);
    check(failure.isEmpty(), failure);
    m_notes << note;

    m_window->layers()->newLayer();
    QElapsedTimer timer;
    timer.start();
    while (m_window->levels()->busy() && timer.elapsed() < 30'000) {
        pump(10);
    }
    m_window->layersDock()->raise();
    pump(50);
    QListWidget* layers = m_window->layersDock()->list();
    for (int row = 0; row < layers->count(); ++row) {
        if (layers->item(row)->flags() & Qt::ItemIsUserCheckable) {
            layers->setCurrentRow(row);
            break;
        }
    }
    failure = checkSelectedCheckBoxes(layers, QStringLiteral("layers"), m_outputDirectory, note);
    check(failure.isEmpty(), failure);
    m_notes << note;
}

void StampsSmokeTest::checkSizes() {
    const QSize saved = m_window->size();
    for (const QSize size : {QSize(1366, 768), QSize(1920, 1080)}) {
        m_window->resize(size);
        pump(300);
        QListWidget* layers = m_window->layersDock()->list();
        QListWidget* stamps = m_window->stampDock()->list();
        m_window->layersDock()->raise();
        m_window->stampDock()->raise();
        pump(100);
        const int layerRows = layers->viewport()->height() / std::max(1, layers->sizeHintForRow(0));
        const int stampRows = stamps->viewport()->height() / std::max(1, stamps->sizeHintForRow(0));
        // Sculpt Tools shares the tool tray with Stamps: to the front for its brush buttons.
        if (auto* tools = m_window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"))) {
            tools->raise();
            pump(100);
        }
        const QString where = QStringLiteral("%1 x %2 (window %3 x %4)")
                                  .arg(size.width())
                                  .arg(size.height())
                                  .arg(m_window->width())
                                  .arg(m_window->height());
        m_notes
            << QStringLiteral("%1: Layers shows %2 rows, Stamps %3").arg(where).arg(layerRows).arg(stampRows);
        check(layerRows >= kMinimumRows,
              QStringLiteral("%1: the Layers list shows %2 rows").arg(where).arg(layerRows));
        // Every brush button of the Sculpt Tools panel wholly in view (none scrolled away).
        int brushesInView = 0;
        int brushes = 0;
        if (auto* tools = m_window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"))) {
            for (QToolButton* button : tools->findChildren<QToolButton*>()) {
                if (button->defaultAction() != nullptr &&
                    button->defaultAction()->objectName().startsWith(QStringLiteral("brush."))) {
                    ++brushes;
                    brushesInView +=
                        button->isVisible() && button->visibleRegion().boundingRect() == button->rect() ? 1
                                                                                                        : 0;
                }
            }
        }
        m_notes << QStringLiteral("%1: %2 of %3 brush buttons in view")
                       .arg(where)
                       .arg(brushesInView)
                       .arg(brushes);
        check(
            brushes == static_cast<int>(sculpt::kBrushKindCount) && brushesInView == brushes,
            QStringLiteral("%1: %2 of %3 brush buttons in view").arg(where).arg(brushesInView).arg(brushes));
        check(stampRows >= kMinimumRows,
              QStringLiteral("%1: the Stamps list shows %2 rows").arg(where).arg(stampRows));
        if (!m_outputDirectory.isEmpty()) {
            m_window->grab().save(
                QDir(m_outputDirectory)
                    .filePath(QStringLiteral("docks_%1x%2.png").arg(size.width()).arg(size.height())));
        }
    }
    m_window->resize(saved);
    pump(100);
}

} // namespace cumadh::app
