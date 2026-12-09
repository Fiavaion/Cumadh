#include "app/panel_checks.h"

#include "app/dock_panels.h"
#include "app/hotkeys.h"
#include "app/main_window.h"

#include <QAction>
#include <QCoreApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMainWindow>
#include <QSet>
#include <QStyleHints>

#include <map>

namespace cumadh::app {
namespace {

// The Windows menu's panel commands and the panels they show (main_window_alphas.cpp).
struct PanelCommand {
    const char* action;
    const char* dock;
};
constexpr PanelCommand kPanels[] = {
    {"window.objectsPanel", "dock.objects"},
    {"window.layersPanel", "dock.layers"},
    {"window.propertiesPanel", "dock.properties"},
    {"window.sculptToolsPanel", "dock.sculptTools"},
    {"window.falloffPanel", "dock.properties"}, // its Falloff section (main_window_alphas.cpp)
    {"window.stampsPanel", "dock.stamps"},
    {"window.stencilsPanel", "dock.stencils"},
    {"window.brushPresetsPanel", "dock.brushPresets"},
    {"window.materialPanel", "dock.material"},
    {"window.lightsPanel", "dock.lights"},
    {"window.cameraPanel", "dock.camera"},
    {"window.viewportFiltersPanel", "dock.viewportFilters"},
    {"window.tabletDiagnostics", "dock.tabletDiagnostics"},
};
// More than any window's focus order: Tab must come back round before this.
constexpr int kMostTabs = 400;

// Lets queued events run for `ms` milliseconds: focus that reaches the viewport's window
// container (a Tab stop of the window) comes back to the container asynchronously, after
// the embedded window is activated, and must not land after the next step has begun.
void pump(int ms = 0) {
    QElapsedTimer timer;
    timer.start();
    do {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    } while (timer.elapsed() < ms);
}

QString describe(const QWidget* widget) {
    if (widget == nullptr) {
        return QStringLiteral("nothing");
    }
    const QDockWidget* dock = panelOf(widget);
    return QStringLiteral("%1 \"%2\" in %3")
        .arg(QString::fromLatin1(widget->metaObject()->className()), widget->objectName(),
             dock != nullptr ? dock->objectName() : QStringLiteral("the window"));
}

// Shown, with a visible region, and the topmost widget at the middle of that region.
bool onScreen(const QWidget* widget) {
    if (!widget->isVisible() || widget->visibleRegion().isEmpty()) {
        return false;
    }
    const QDockWidget* dock = panelOf(widget);
    if (dock != nullptr && !panelOnScreen(dock)) {
        return false;
    }
    const QWidget* top = widget->window();
    const QPoint middle = widget->mapTo(top, widget->visibleRegion().boundingRect().center());
    const QWidget* there = top->childAt(middle);
    return there == widget || widget->isAncestorOf(there);
}

// Moves the focus on from `target` as a keyboard user would: Tab, except from the viewport,
// where Tab is MUDBOX_PARITY §8 Next Tool Tray and Ctrl+Tab moves on (MainWindow::eventFilter,
// told in the viewport's accessible description).
void pressTab(QWidget* target) {
    const auto* window = qobject_cast<const QMainWindow*>(target->window());
    const Qt::KeyboardModifiers modifiers =
        window != nullptr && window->centralWidget() == target ? Qt::ControlModifier : Qt::NoModifier;
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Tab, modifiers);
    QCoreApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Tab, modifiers);
    QCoreApplication::sendEvent(target, &release);
}

} // namespace

void checkPanelKeyboard(MainWindow* window, QStringList& notes, QStringList& failures) {
    std::map<QDockWidget*, bool> shown;
    for (QDockWidget* dock : window->findChildren<QDockWidget*>()) {
        shown[dock] = dock->isVisible();
    }
    QSet<QString> offScreen; // each widget reported once
    QStringList stops;
    // Tab to every control, as Windows and Linux do. macOS stops only at text and list
    // controls unless the user turns Keyboard Navigation on (Qt's TabFocusBehavior follows
    // it); the ring checked here is Cumadh's own focus order, the same on each platform.
    QStyleHints* hints = QGuiApplication::styleHints();
    const Qt::TabFocusBehavior tabBehaviour = hints->tabFocusBehavior();
    hints->setTabFocusBehavior(Qt::TabFocusAllControls);
    for (const PanelCommand& panel : kPanels) {
        QAction* action = window->hotkeys()->action(QString::fromLatin1(panel.action));
        auto* dock = window->findChild<QDockWidget*>(QString::fromLatin1(panel.dock));
        if (action == nullptr || dock == nullptr) {
            failures << QStringLiteral("panels: no %1 command or no %2").arg(panel.action, panel.dock);
            continue;
        }
        pump(100);
        action->trigger();
        pump(100);
        QWidget* start = dock->window()->focusWidget();
        if (!panelOnScreen(dock)) {
            failures << QStringLiteral("panels: %1 left %2 off screen").arg(panel.action, panel.dock);
            continue;
        }
        if (start == nullptr || !dock->isAncestorOf(start) || !onScreen(start)) {
            failures << QStringLiteral("panels: %1 put the focus on %2, not on a control of %3 on screen "
                                       "(content enabled %4, region %5)")
                            .arg(panel.action, describe(start), panel.dock)
                            .arg(dock->widget()->isEnabled())
                            .arg(QStringLiteral("%1,%2 %3x%4")
                                     .arg(dock->visibleRegion().boundingRect().x())
                                     .arg(dock->visibleRegion().boundingRect().y())
                                     .arg(dock->visibleRegion().boundingRect().width())
                                     .arg(dock->visibleRegion().boundingRect().height()));
            continue;
        }
        // Tab all the way round from there.
        int tabs = 0;
        QWidget* focus = start;
        do {
            pressTab(focus);
            focus = dock->window()->focusWidget();
            ++tabs;
            if (focus != nullptr && !onScreen(focus) && !offScreen.contains(describe(focus))) {
                offScreen.insert(describe(focus));
                failures << QStringLiteral("panels: Tab from %1 reached %2, which is not on screen")
                                .arg(panel.dock, describe(focus));
            }
        } while (focus != nullptr && focus != start && tabs < kMostTabs);
        if (focus != start) {
            failures << QStringLiteral("panels: Tab from %1 did not come back round in %2 presses (at %3)")
                            .arg(panel.dock)
                            .arg(kMostTabs)
                            .arg(describe(focus));
        }
        stops << QStringLiteral("%1 %2").arg(panel.dock).arg(tabs);
    }
    notes << QStringLiteral(
                 "panels: every Windows panel command showed its panel in front with the focus inside; "
                 "Tab stops round the window from each: %1")
                 .arg(stops.join(QStringLiteral(", ")));
    hints->setTabFocusBehavior(tabBehaviour);

    // Back as arranged (layout_presets.h): the same panels shown, Layers and Sculpt Tools in
    // front, the viewport focused.
    for (const auto& [dock, visible] : shown) {
        dock->setVisible(visible);
    }
    window->findChild<QDockWidget*>(QStringLiteral("dock.layers"))->raise();
    window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"))->raise();
    if (QWidget* central = window->centralWidget()) {
        central->setFocus(Qt::OtherFocusReason);
    }
    pump();
}

} // namespace cumadh::app
