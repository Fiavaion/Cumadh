#include "app/smoke_tutorial.h"

#include "app/alpha_shelf.h"
#include "app/app_settings.h"
#include "app/dock_panels.h"
#include "app/help/docs_locator.h"
#include "app/help/help_browser.h"
#include "app/help/tutorial_controller.h"
#include "app/help/tutorial_dock.h"
#include "app/hotkey_focus_checks.h"
#include "app/hotkeys.h"
#include "app/layout_presets.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/project_controller.h"
#include "app/properties_dock.h"
#include "app/qt_paths.h"
#include "app/smoke_test.h"
#include "app/smoke_ui_checks.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/scene/scene.h"
#include "io/starter_library.h"
#include "paint/channel.h"

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QListWidget>
#include <QMenu>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QWindow>

// QWindowSystemInterface is Qt's (semi-public, "qpa") entry point for platform input;
// flushing it delivers the synthetic input at once (as smoke_workflow.cpp does).
#include <qpa/qwindowsysteminterface.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

// Qt Test's input injection, exported by QtGui (see smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {

namespace {

constexpr int kStepTimeoutMs = 120'000;
constexpr int kQuitTimeoutMs = 60'000;

void pump(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

} // namespace

TutorialSmokeTest::TutorialSmokeTest(MainWindow* window, QString outputDirectory)
    : m_window(window), m_outputDirectory(std::move(outputDirectory)) {
    connect(window->project(), &ProjectController::saved, this,
            [this](bool ok, const QString&) { m_saved = ok ? 1 : 0; });
}

void TutorialSmokeTest::start() { QTimer::singleShot(0, this, &TutorialSmokeTest::run); }

void TutorialSmokeTest::check(bool ok, const QString& what) {
    if (!ok) {
        m_failures << what;
    }
}

bool TutorialSmokeTest::waitFrames(int frames, int timeoutMs) {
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

bool TutorialSmokeTest::waitIdle(int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    const auto idle = [this] {
        return m_window->levels()->idle() && !m_window->strokes()->strokeInProgress() &&
               !m_window->project()->busy();
    };
    while (!idle() && timer.elapsed() < timeoutMs) {
        pump(10);
    }
    pump(20); // the tutorial judges the step on the next turn of the event loop
    return idle();
}

bool TutorialSmokeTest::waitForStep(std::size_t index, const QString& what) {
    const TutorialController* tutorial = m_window->tutorial();
    QElapsedTimer timer;
    timer.start();
    while (tutorial->progress().current() < index && timer.elapsed() < kStepTimeoutMs) {
        pump(10);
    }
    if (tutorial->progress().current() != index) {
        check(false, QStringLiteral("%1: the tutorial is on step %2, not %3")
                         .arg(what)
                         .arg(tutorial->progress().current() + 1)
                         .arg(index + 1));
        return false;
    }
    check(tutorial->progress().status(index - 1) == tutorial::Status::Done,
          QStringLiteral("%1: step %2 is not marked done").arg(what).arg(index));
    check(!tutorial->dock()->feedback().isEmpty(), QStringLiteral("%1: the panel did not say so").arg(what));
    m_notes << QStringLiteral("%1 done").arg(what);
    savePicture(tutorial->dock(), QStringLiteral("tutorial_step_%1").arg(index));
    return true;
}

void TutorialSmokeTest::savePicture(QWidget* widget, const QString& name) {
    if (m_outputDirectory.isEmpty()) {
        return;
    }
    const QString path = QDir(m_outputDirectory).filePath(name + QStringLiteral(".png"));
    check(widget->grab().save(path), QStringLiteral("cannot save %1").arg(path));
}

bool TutorialSmokeTest::trigger(const QString& id) {
    QAction* action = m_window->hotkeys()->action(id);
    if (action == nullptr) {
        check(false, QStringLiteral("no %1 action").arg(id));
        return false;
    }
    action->trigger();
    return true;
}

QPointF TutorialSmokeTest::centre() const {
    const QSize size = m_window->viewport()->size();
    return {size.width() / 2.0, size.height() / 2.0};
}

void TutorialSmokeTest::drag(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, QPointF from,
                             QPointF to) {
    QWindow* window = m_window->viewport();
    const auto send = [&](QPointF at, Qt::MouseButtons state, Qt::MouseButton changed, QEvent::Type type) {
        qt_handleMouseEvent(window, at, window->mapToGlobal(at), state, changed, type, modifiers,
                            m_timestamp);
        QWindowSystemInterface::flushWindowSystemEvents();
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

void TutorialSmokeTest::stroke(double row) {
    const QPointF from = centre() + QPointF(-50.0, row);
    drag(Qt::LeftButton, Qt::NoModifier, from, from + QPointF(100.0, 8.0));
    m_window->strokes()->waitForStrokes();
}

void TutorialSmokeTest::run() {
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    check(waitFrames(3, 30000), QStringLiteral("no frames at start"));
    if (m_failures.isEmpty() && firstRun() && panelChecks() && steps()) {
        if (help() && starters()) {
            firstRunLayout(); // last: it resizes the window and leaves it at the narrow size
        }
    }
    finish();
}

// 1. The first-run flag starts the tutorial once.
bool TutorialSmokeTest::firstRun() {
    TutorialController* tutorial = m_window->tutorial();
    {
        QSettings settings = appSettings(); // Qt's test location in scripted runs
        settings.remove(TutorialController::firstRunKey());
    }
    if (!tutorial->startIfFirstRun()) {
        check(false, QStringLiteral("the first run did not start the tutorial"));
        return false;
    }
    check(appSettings().value(TutorialController::firstRunKey()).toBool(),
          QStringLiteral("the first-run flag was not set"));
    check(!tutorial->startIfFirstRun(), QStringLiteral("a second launch started the tutorial again"));
    check(tutorial->sceneError().isEmpty(),
          QStringLiteral("the tutorial scene did not open: %1").arg(tutorial->sceneError()));
    const Scene* scene = m_window->viewport()->scene();
    check(scene != nullptr && scene->objects.size() == 1,
          QStringLiteral("the tutorial scene is not one object (%1)").arg(TutorialController::scenePath()));
    check(tutorial->dock()->isVisible(), QStringLiteral("the Tutorial panel is not shown"));
    check(tutorial->active() && tutorial->progress().current() == 0,
          QStringLiteral("the tutorial is not at its first step"));
    check(waitFrames(3, 30000), QStringLiteral("no frames after opening the tutorial scene"));
    m_window->viewport()->frameAll();
    check(waitIdle(30000), QStringLiteral("not idle after opening the scene"));
    // Opened, not edited: nothing to save on quit and nothing to autosave yet.
    check(!m_window->project()->isModified() && !m_window->isWindowModified(),
          QStringLiteral("the tutorial scene opened marked modified"));
    savePicture(tutorial->dock(), QStringLiteral("tutorial_step_0"));
    return m_failures.isEmpty();
}

// 1b. The tutorial on a first run, at a full-screen and at a half-screen window: its buttons are
// wholly in view and the right column keeps the width it had without the Tutorial (the columns
// were squeezed to their least widths, S6 problem b). Each size starts from the built-in
// Sculpting preset, as a fresh profile's first launch does.
bool TutorialSmokeTest::firstRunLayout() {
    TutorialController* tutorial = m_window->tutorial();
    TutorialDock* dock = tutorial->dock();
    const auto settle = [] {
        pump(300);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    if (m_window->isMaximized()) {
        m_window->showNormal();
    }
    struct Target {
        int width;
        int height;
        const char* name;
    };
    const Target targets[] = {{1920, 1040, "1920 x 1080"}, {640, 690, "half of 1920 x 1080 at 150 %"}};
    for (const Target& target : targets) {
        const QString where = QString::fromLatin1(target.name);
        dock->hide();
        m_window->layoutPresets()->reset();
        const QSize frame = m_window->frameGeometry().size() - m_window->size();
        m_window->resize(QSize(target.width, target.height) - frame);
        settle();
        QDockWidget* properties = m_window->propertiesDock();
        const int widthBefore = properties->width();
        const int viewportBefore = m_window->centralWidget()->width();

        tutorial->restart(); // what a first launch does once the window is shown
        settle();
        m_window->viewport()->frameAll();
        check(waitIdle(30000), QStringLiteral("%1: not idle after the first-run tutorial").arg(where));
        settle();

        const int widthAfter = properties->width();
        const int leastWidth = properties->minimumSizeHint().width();
        m_notes << QStringLiteral("first run at %1: window %2 wide, viewport %3 (was %4); Properties %5 wide "
                                  "(was %6, least %7); Tutorial %8 x %9; Properties %10 high")
                       .arg(where)
                       .arg(m_window->frameGeometry().width())
                       .arg(m_window->centralWidget()->width())
                       .arg(viewportBefore)
                       .arg(widthAfter)
                       .arg(widthBefore)
                       .arg(leastWidth)
                       .arg(dock->width())
                       .arg(dock->height())
                       .arg(properties->height());
        check(widthAfter >= widthBefore - 2 && widthAfter >= leastWidth - 2,
              QStringLiteral("first run at %1: the right column is %2 wide, less than it was (%3) or its "
                             "least (%4)")
                  .arg(where)
                  .arg(widthAfter)
                  .arg(widthBefore)
                  .arg(leastWidth));
        for (QPushButton* button : {dock->backButton(), dock->skipButton(), dock->restartButton()}) {
            const bool whole =
                button->isVisible() && button->visibleRegion().boundingRect() == button->rect();
            check(whole, QStringLiteral("first run at %1: the Tutorial's %2 button is clipped or hidden")
                             .arg(where, button->text()));
        }
        check(panelOnScreen(properties) && panelOnScreen(dock),
              QStringLiteral("first run at %1: the Properties or Tutorial panel is off screen").arg(where));
        if (!m_outputDirectory.isEmpty()) {
            check(m_window->grab().save(
                      QDir(m_outputDirectory).filePath(QStringLiteral("first_run_%1.png").arg(target.width))),
                  QStringLiteral("cannot save the first-run picture"));
        }
    }
    return m_failures.isEmpty();
}

// 2. The panel's keyboard and accessibility, and its Skip Step and Back buttons.
bool TutorialSmokeTest::panelChecks() {
    TutorialDock* dock = m_window->tutorial()->dock();
    for (QPushButton* button :
         {dock->backButton(), dock->skipButton(), dock->restartButton(), dock->guideButton()}) {
        check(!button->text().isEmpty(), QStringLiteral("a tutorial button has no name"));
        check(button->focusPolicy() == Qt::TabFocus,
              QStringLiteral("the %1 button is not Tab-only focus").arg(button->text()));
    }
    check(!dock->stepList()->accessibleName().isEmpty(),
          QStringLiteral("the step list has no accessible name"));
    check(dock->stepList()->count() == static_cast<int>(tutorial::Progress::count()),
          QStringLiteral("the step list does not list every step"));
    // The window's keyboard checks with the Tutorial panel shown: unique mnemonics, focus frames
    // on focusable labels and item views, Tab reaching only controls on screen (smoke_ui_checks.h).
    const QStringList uiFailures = runUiChecks(m_window, QString(), m_notes);
    check(uiFailures.isEmpty(),
          QStringLiteral("keyboard checks: %1").arg(uiFailures.join(QStringLiteral("; "))));
    check(dock->isVisible(), QStringLiteral("the keyboard checks closed the Tutorial panel"));
    // Their synthetic input may have moved the camera or the tutorial on: start it afresh.
    m_window->tutorial()->restart();
    m_window->viewport()->frameAll();
    check(waitIdle(30000), QStringLiteral("not idle after restarting the tutorial"));
    for (const char* id : {"help.userGuide", "help.hotkeys", "help.startTutorial"}) {
        check(m_window->hotkeys()->action(QLatin1String(id)) != nullptr,
              QStringLiteral("%1 is not in the hotkey table").arg(QLatin1String(id)));
    }
    check(m_window->hotkeys()->map().defaultShortcut("help.userGuide") == "F1",
          QStringLiteral("User Guide's default key is not F1"));

    const TutorialController* tutorial = m_window->tutorial();
    dock->skipButton()->click();
    check(tutorial->progress().current() == 1 && tutorial->progress().status(0) == tutorial::Status::Skipped,
          QStringLiteral("Skip Step did not skip the first step"));
    check(dock->backButton()->isEnabled(), QStringLiteral("Back is disabled on the second step"));
    dock->backButton()->click();
    check(tutorial->progress().current() == 0 && tutorial->progress().status(0) == tutorial::Status::Pending,
          QStringLiteral("Back did not return to the first step"));
    check(!dock->backButton()->isEnabled(), QStringLiteral("Back is enabled on the first step"));
    return m_failures.isEmpty();
}

// 3. Every step, as a user does it.
bool TutorialSmokeTest::steps() {
    StrokeController* strokes = m_window->strokes();

    // Look around: §2 Alt+left (tumble), Alt+middle (track), Alt+right (dolly).
    drag(Qt::LeftButton, Qt::AltModifier, centre(), centre() + QPointF(60, 0));
    drag(Qt::MiddleButton, Qt::AltModifier, centre(), centre() + QPointF(30, 20));
    // Diagonally down and to the right, as QA dragged it (QA 2026-10: right and down cancelled
    // out and the step never counted the dolly).
    drag(Qt::RightButton, Qt::AltModifier, centre(), centre() + QPointF(40, 40));
    check(waitIdle(30000), QStringLiteral("not idle after navigating"));
    if (!waitForStep(1, QStringLiteral("Look around"))) {
        return false;
    }
    check(!m_window->project()->isModified(), QStringLiteral("looking around marked the scene modified"));
    m_window->viewport()->frameAll(); // the head in view again for the strokes

    // The Sculpt brush clicked in the Sculpt Tools panel, as the step says, then B and a drag
    // (size), M and a drag (strength): §8. The click focuses the button and the keys go through
    // Qt's platform input path (QA 2026-10 B1: the focused button kept the first B, so the drag
    // sculpted instead of sizing the brush).
    QToolButton* sculptButton = trayButton(m_window, QStringLiteral("brush.sculpt"));
    if (sculptButton == nullptr) {
        check(false, QStringLiteral("no Sculpt button in the Sculpt Tools panel"));
        return false;
    }
    clickLikeUser(sculptButton);
    check(strokes->brush() == sculpt::BrushKind::Sculpt,
          QStringLiteral("clicking the Sculpt button did not choose the Sculpt brush"));
    check(QApplication::focusWidget() == sculptButton,
          QStringLiteral(
              "clicking the Sculpt button did not focus it, so step 2 does not test B after a click"));
    const float sizeBefore = strokes->activePreset().size;
    const float strengthBefore = strokes->activePreset().strength;
    pressLikeUser(Qt::Key_B, QStringLiteral("b"));
    drag(Qt::LeftButton, Qt::NoModifier, centre(), centre() + QPointF(40, 0));
    strokes->waitForStrokes();
    check(strokes->activePreset().size != sizeBefore,
          QStringLiteral("B then a drag after clicking the Sculpt button did not change the brush size"));
    check(!m_window->project()->isModified(),
          QStringLiteral(
              "B then a drag after clicking the Sculpt button sculpted instead of sizing the brush"));
    pressLikeUser(Qt::Key_M, QStringLiteral("m"));
    drag(Qt::LeftButton, Qt::NoModifier, centre(), centre() + QPointF(20, 0));
    strokes->waitForStrokes();
    check(strokes->activePreset().strength != strengthBefore,
          QStringLiteral("M then a drag did not change the brush strength"));
    check(waitIdle(30000), QStringLiteral("not idle after sizing the brush"));
    check(!m_window->project()->isModified(), QStringLiteral("sizing the brush marked the scene modified"));
    if (!waitForStep(2, QStringLiteral("Set up the Sculpt brush"))) {
        return false;
    }
    m_notes << QStringLiteral("brush size %1, strength %2")
                   .arg(strokes->activePreset().size)
                   .arg(strokes->activePreset().strength);

    // X, then a stroke: §3 Mirror, §8 X.
    trigger(QStringLiteral("symmetry.worldX"));
    stroke(-20.0);
    check(waitIdle(30000), QStringLiteral("not idle after the mirrored stroke"));
    // The first stroke on the scene is its first edit.
    check(m_window->project()->isModified() && m_window->isWindowModified(),
          QStringLiteral("the tutorial scene is not marked modified after a stroke"));
    if (!waitForStep(3, QStringLiteral("Sculpt with mirror"))) {
        return false;
    }

    // Shift+D, then Page Down: §7, §8.
    trigger(QStringLiteral("mesh.addLevel"));
    check(waitIdle(kStepTimeoutMs), QStringLiteral("adding a level did not finish"));
    trigger(QStringLiteral("mesh.stepDown"));
    check(waitIdle(kStepTimeoutMs), QStringLiteral("stepping down did not finish"));
    if (!waitForStep(4, QStringLiteral("Add a subdivision level"))) {
        return false;
    }

    // Page Up, a new layer, a stroke on it, its opacity in the Layers panel: §7.
    trigger(QStringLiteral("mesh.stepUp"));
    check(waitIdle(kStepTimeoutMs), QStringLiteral("stepping up did not finish"));
    trigger(QStringLiteral("layer.new"));
    check(waitIdle(kStepTimeoutMs), QStringLiteral("the new layer did not finish"));
    stroke(10.0);
    check(waitIdle(30000), QStringLiteral("not idle after the layer stroke"));
    auto* opacity = m_window->findChild<QSpinBox*>(QStringLiteral("layers.opacitySpin"));
    if (opacity == nullptr) {
        check(false, QStringLiteral("no layer opacity box"));
        return false;
    }
    opacity->setValue(50);
    check(waitIdle(kStepTimeoutMs), QStringLiteral("the opacity change did not finish"));
    if (!waitForStep(5, QStringLiteral("Sculpt on a layer"))) {
        return false;
    }

    // The Freeze brush and a stroke over the middle: §3 Freeze, §7.
    trigger(QStringLiteral("brush.freeze"));
    stroke(0.0);
    check(waitIdle(30000), QStringLiteral("not idle after the freeze stroke"));
    if (!waitForStep(6, QStringLiteral("Freeze part of the model"))) {
        return false;
    }

    // P, the Diffuse channel set up (what Paint > Set Up Channel's dialog does when accepted),
    // a colour, a stroke: §9.
    trigger(QStringLiteral("paint.mode"));
    // Paint mode opens the Material and Lights panels; the tutorial's panel, which shares
    // their place, must stay in front (QA 2026-10: step 7 was hidden behind Material).
    QCoreApplication::processEvents();
    check(panelOnScreen(m_window->tutorial()->dock()),
          QStringLiteral("entering paint mode hid the Tutorial panel behind another panel"));
    QString error;
    PaintController* paint = m_window->paint();
    if (!paint->setupChannel(1024, paint::defaultFormat(paint::PaintChannel::Diffuse), &error)) {
        check(false, QStringLiteral("the Diffuse channel was not set up: %1").arg(error));
        return false;
    }
    paint->setColour({0.9f, 0.2f, 0.1f});
    check(waitIdle(30000), QStringLiteral("not idle after setting up the channel"));
    stroke(30.0);
    check(waitIdle(30000), QStringLiteral("not idle after the paint stroke"));
    if (!waitForStep(7, QStringLiteral("Paint a colour"))) {
        return false;
    }

    // Save (File > Save Project As's dialog gives the path; the save itself is the same).
    const QString folder = m_outputDirectory.isEmpty() ? m_temporary.path() : m_outputDirectory;
    const QString file = QDir(folder).filePath(QStringLiteral("tutorial.cumadh"));
    QFile::remove(file);
    m_window->project()->saveTo(file);
    QElapsedTimer timer;
    timer.start();
    while (m_saved < 0 && timer.elapsed() < kStepTimeoutMs) {
        pump(10);
    }
    check(m_saved == 1, QStringLiteral("the project was not saved"));
    if (!waitForStep(tutorial::Progress::count(), QStringLiteral("Save your project"))) {
        return false;
    }
    TutorialDock* dock = m_window->tutorial()->dock();
    check(m_window->tutorial()->progress().finished(), QStringLiteral("the tutorial is not finished"));
    check(dock->guideButton()->isVisible(),
          QStringLiteral("the last page has no Open the User Guide button"));
    check(!dock->skipButton()->isEnabled(), QStringLiteral("Skip Step is enabled on the last page"));
    m_notes << QStringLiteral("last page: %1").arg(dock->heading());

    // Reopened in clay (matcap) shading, the painted project shows its paint: lit shading
    // (QA 2026-10: it reopened looking unpainted until L).
    m_window->lighting()->setShading(render::ShadingMode::Matcap);
    int opened = -1;
    const QMetaObject::Connection connection = connect(m_window->project(), &ProjectController::opened, this,
                                                       [&opened](bool ok) { opened = ok ? 1 : 0; });
    m_window->project()->open(file);
    timer.restart();
    while (opened < 0 && timer.elapsed() < kStepTimeoutMs) {
        pump(10);
    }
    disconnect(connection);
    check(opened == 1, QStringLiteral("the saved tutorial project did not open again"));
    check(m_window->lighting()->shading() == render::ShadingMode::Lit,
          QStringLiteral("the reopened painted project is not in lit shading, so its paint is not shown"));
    return m_failures.isEmpty();
}

// 4. Help > User Guide and Help > Hotkeys, and every page the guide's front page links to.
bool TutorialSmokeTest::help() {
    trigger(QStringLiteral("help.userGuide"));
    HelpBrowser* browser = m_window->helpBrowser();
    if (browser == nullptr || !browser->isVisible()) {
        check(false, QStringLiteral("Help > User Guide showed no window"));
        return false;
    }
    check(browser->pageFound() && browser->currentPage() == QLatin1String(kGuideIndexPage),
          QStringLiteral("the guide opened at '%1' in %2, not index.md")
              .arg(browser->currentPage(), browser->docsDirectory()));
    savePicture(browser, QStringLiteral("help_index"));
    QFile index(QDir(browser->docsDirectory()).filePath(QLatin1String(kGuideIndexPage)));
    check(index.open(QIODevice::ReadOnly), QStringLiteral("cannot read index.md"));
    const QStringList links = localLinkTargets(QString::fromUtf8(index.readAll()));
    check(links.size() >= 10, QStringLiteral("index.md links to only %1 pages").arg(links.size()));
    for (const QString& link : links) {
        browser->showPage(link);
        check(browser->pageFound() && browser->browser()->toPlainText().size() > 200,
              QStringLiteral("the guide page %1 was not found or is empty").arg(link));
    }
    trigger(QStringLiteral("help.hotkeys"));
    check(browser->currentPage() == QLatin1String(kHotkeysPage) &&
              browser->browser()->toPlainText().contains(QStringLiteral("Shift+D")),
          QStringLiteral("Help > Hotkeys did not show the cheat sheet"));
    savePicture(browser, QStringLiteral("help_hotkeys"));
    m_notes << QStringLiteral("guide: %1 pages from %2").arg(links.size()).arg(browser->docsDirectory());
    browser->close();
    return m_failures.isEmpty();
}

// 5. File > New From Starter (fix request C-003): every starter the library lists has its
// item in its kind's submenu, named as the index names it (the item's text is its accessible
// name), and opens
// as one unmodified object of that name. The saved tutorial project asks nothing first.
bool TutorialSmokeTest::starters() {
    std::string error;
    const std::optional<io::StarterLibrary> library = io::loadStarterLibrary(
        toPath(QDir(defaultAssetsDirectory()).filePath(QStringLiteral("starters"))), error);
    check(library.has_value(),
          QStringLiteral("the starter library did not load: %1").arg(QString::fromStdString(error)));
    const QMenu* menu = m_window->findChild<QMenu*>(QStringLiteral("file.starterMenu"));
    check(menu != nullptr, QStringLiteral("File > New From Starter is missing"));
    if (!library || menu == nullptr) {
        return false;
    }
    for (const io::StarterEntry& entry : library->entries) {
        const QString id = QStringLiteral("file.starter.") + QString::fromStdString(entry.id);
        const QString name = QString::fromStdString(entry.name);
        QAction* action = m_window->hotkeys()->action(id);
        const QList<QMenu*> submenus = menu->findChildren<QMenu*>();
        const bool listed = std::any_of(submenus.begin(), submenus.end(), [action](const QMenu* submenu) {
            return submenu->actions().contains(action);
        });
        check(action != nullptr && listed && action->text() == name,
              QStringLiteral("%1 is not in File > New From Starter as \"%2\"").arg(id, name));
        if (action == nullptr) {
            continue;
        }
        action->trigger();
        check(waitIdle(30000) && waitFrames(2, 30000), QStringLiteral("%1 did not open").arg(name));
        const Scene* scene = m_window->viewport()->scene();
        check(scene != nullptr && scene->objects.size() == 1 && scene->objects.front().name == entry.name,
              QStringLiteral("%1 did not open as one object named %1").arg(name));
        check(!m_window->project()->isModified(), QStringLiteral("%1 opened marked modified").arg(name));
    }
    m_notes << QStringLiteral("%1 starters opened from File > New From Starter").arg(library->entries.size());
    return m_failures.isEmpty();
}

void TutorialSmokeTest::finish() {
    const int validation = validationErrorCount();
    check(validation == 0, QStringLiteral("%1 Vulkan validation errors").arg(validation));
    if (m_failures.isEmpty()) {
        // The saved project leaves nothing to ask about, so the window closes at once.
        QTimer::singleShot(kQuitTimeoutMs, [] {
            reportSmokeResult(SmokeResult::Timeout, QStringLiteral("FAIL, the process did not quit"));
            QCoreApplication::exit(static_cast<int>(SmokeResult::Timeout));
        });
        if (m_window->close()) {
            reportSmokeResult(SmokeResult::Pass,
                              QStringLiteral("PASS; ") + m_notes.join(QStringLiteral("; ")));
            return;
        }
        m_failures << QStringLiteral("closing the window was refused");
    }
    const SmokeResult result = validation != 0 ? SmokeResult::ValidationErrors : SmokeResult::BrokenPromise;
    reportSmokeResult(result, QStringLiteral("FAIL: ") + (m_failures + m_notes).join(QStringLiteral("; ")));
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
