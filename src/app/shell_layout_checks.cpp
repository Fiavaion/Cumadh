#include "app/shell_layout_checks.h"

#include "app/app_settings.h"
#include "app/colour_contrast.h"
#include "app/colour_theme.h"
#include "app/dock_panels.h"
#include "app/help/tutorial_controller.h"
#include "app/help/tutorial_dock.h"
#include "app/hotkeys.h"
#include "app/layout_presets.h"
#include "app/main_window.h"
#include "app/properties/collapsible_section.h"
#include "app/properties/falloff_section.h"
#include "app/properties_dock.h"
#include "app/tool_tile.h"

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QImage>
#include <QKeySequence>
#include <QListView>
#include <QMenu>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTabBar>
#include <QToolButton>

#include <string_view>

namespace cumadh::app {
namespace {

void settle() {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 100) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    // Qt retires the tab bars of dock groups it breaks up with deleteLater, which a nested
    // processEvents never runs: without this they stayed on screen (and in the Tab order) for the
    // checks after these, though the running app's event loop deletes them at once.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

QDockWidget* dockNamed(MainWindow* window, const char* name) {
    return window->findChild<QDockWidget*>(QString::fromLatin1(name));
}

// The menu `actionId`'s action sits in, or null.
QMenu* menuOf(MainWindow* window, const char* actionId) {
    QAction* action = window->hotkeys()->action(QString::fromLatin1(actionId));
    if (action == nullptr) {
        return nullptr;
    }
    for (QObject* object : action->associatedObjects()) {
        if (auto* menu = qobject_cast<QMenu*>(object)) {
            return menu;
        }
    }
    return nullptr;
}

void checkTabsOnTop(MainWindow* window, QStringList& notes, QStringList& failures) {
    int groups = 0;
    for (QTabBar* bar : window->findChildren<QTabBar*>(Qt::FindDirectChildrenOnly)) {
        if (!bar->isVisible() || bar->count() < 2) {
            continue;
        }
        // The panel in front of this group: the docked one titled as the current tab, in view.
        const QString title = bar->tabText(bar->currentIndex());
        QDockWidget* front = nullptr;
        for (QDockWidget* dock : window->findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
            if (dock->windowTitle() == title && !dock->isFloating() && !dock->visibleRegion().isEmpty()) {
                front = dock;
            }
        }
        if (front == nullptr) {
            continue;
        }
        ++groups;
        const QRect tabs = bar->geometry();
        const QRect panel = front->geometry();
        if (tabs.bottom() > panel.top() + 1 || tabs.top() >= panel.top()) {
            failures << QStringLiteral(
                            "shell: the tab bar of %1 (y %2 to %3) is not above the panel (top %4)")
                            .arg(front->objectName())
                            .arg(tabs.top())
                            .arg(tabs.bottom())
                            .arg(panel.top());
        }
    }
    notes << QStringLiteral("shell: %1 tab groups, each tab bar above its panels").arg(groups);
    if (groups < 2) {
        failures << QStringLiteral("shell: %1 tab groups found, not the tool tray and the right column")
                        .arg(groups);
    }
}

void checkGroup(MainWindow* window, const char* where, Qt::DockWidgetArea area,
                std::initializer_list<const char*> names, QStringList& failures) {
    QDockWidget* first = dockNamed(window, *names.begin());
    if (first == nullptr) {
        failures << QStringLiteral("shell: no %1").arg(QString::fromLatin1(*names.begin()));
        return;
    }
    const QList<QDockWidget*> together = window->tabifiedDockWidgets(first);
    for (const char* name : names) {
        QDockWidget* dock = dockNamed(window, name);
        if (dock == nullptr || window->dockWidgetArea(dock) != area || dock->isFloating() ||
            (dock != first && !together.contains(dock))) {
            failures << QStringLiteral("shell: %1 is not in the %2 tab group")
                            .arg(QString::fromLatin1(name), QString::fromLatin1(where));
        }
    }
}

void checkArrangement(MainWindow* window, QStringList& notes, QStringList& failures) {
    // Material starts closed in Sculpting: open it so its place in the tray can be seen.
    QDockWidget* material = dockNamed(window, "dock.material");
    const bool materialShown = material != nullptr && material->isVisible();
    if (material != nullptr) {
        material->show();
        settle();
    }
    checkGroup(window, "tool tray", Qt::BottomDockWidgetArea,
               {"dock.sculptTools", "dock.paintTools", "dock.stamps", "dock.stencils", "dock.brushPresets",
                "dock.material"},
               failures);
    if (QDockWidget* tray = dockNamed(window, "dock.sculptTools")) {
        const qsizetype together = window->tabifiedDockWidgets(tray).size() + 1;
        notes << QStringLiteral("shell: the tool tray has %1 panels").arg(together);
        if (together != 6 || dockNamed(window, "dock.falloff") != nullptr) {
            failures
                << QStringLiteral("shell: the tool tray has %1 panels, not 6 (no Falloff)").arg(together);
        }
    }
    checkGroup(window, "right column", Qt::RightDockWidgetArea,
               {"dock.layers", "dock.paintLayers", "dock.objects"}, failures);
    if (material != nullptr && !materialShown) {
        material->hide();
    }
    for (QDockWidget* dock : window->findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
        if (window->dockWidgetArea(dock) == Qt::LeftDockWidgetArea && dock->isVisible()) {
            failures << QStringLiteral("shell: %1 is in a left column").arg(dock->objectName());
        }
    }
    QDockWidget* tray = dockNamed(window, "dock.sculptTools");
    QDockWidget* layers = dockNamed(window, "dock.layers");
    if (tray != nullptr && layers != nullptr) {
        notes << QStringLiteral(
                     "shell: window %1 x %2, viewport %3 x %4, tool tray %5 x %6, right column %7 x %8")
                     .arg(window->width())
                     .arg(window->height())
                     .arg(window->centralWidget()->width())
                     .arg(window->centralWidget()->height())
                     .arg(tray->width())
                     .arg(tray->height())
                     .arg(layers->width())
                     .arg(layers->height());
        if (tray->geometry().top() < window->centralWidget()->geometry().bottom()) {
            failures << QStringLiteral("shell: the tool tray is not under the viewport");
        }
    }
}

// MUDBOX_PARITY §1 Properties (right): alone at the top of the right column, above the Layers
// group; the Tutorial, when shown, in its own place between them, so Layers stays on screen
// beside it (S1's screenshots: its step "in the Layers panel, click New" hid Layers).
void checkRightColumn(MainWindow* window, QStringList& notes, QStringList& failures) {
    PropertiesDock* properties = window->propertiesDock();
    QDockWidget* layers = dockNamed(window, "dock.layers");
    QDockWidget* tutorial = window->tutorial()->dock();
    if (properties == nullptr || layers == nullptr || tutorial == nullptr) {
        failures << QStringLiteral("shell: no Properties, Layers or Tutorial panel");
        return;
    }
    // The panel in front of the Layers group (Qt moves the others off screen).
    for (QDockWidget* dock : window->tabifiedDockWidgets(layers)) {
        if (!panelOnScreen(layers) && panelOnScreen(dock)) {
            layers = dock;
        }
    }
    notes << QStringLiteral("shell: in front of the Layers group: %1").arg(layers->objectName());
    if (window->dockWidgetArea(properties) != Qt::RightDockWidgetArea || properties->isFloating() ||
        !window->tabifiedDockWidgets(properties).isEmpty() || !panelOnScreen(properties)) {
        failures << QStringLiteral("shell: Properties is not on screen alone in the right column");
    }
    if (properties->geometry().bottom() >= layers->geometry().top()) {
        failures << QStringLiteral("shell: Properties (bottom %1) is not above Layers (top %2)")
                        .arg(properties->geometry().bottom())
                        .arg(layers->geometry().top());
    }
    const bool tutorialShown = tutorial->isVisible();
    tutorial->show();
    settle();
    const QRect p = properties->geometry();
    const QRect t = tutorial->geometry();
    const QRect l = layers->geometry();
    notes << QStringLiteral(
                 "shell: right column with the Tutorial: Properties %1 high, Tutorial %2, Layers %3")
                 .arg(p.height())
                 .arg(t.height())
                 .arg(l.height());
    if (window->dockWidgetArea(tutorial) != Qt::RightDockWidgetArea ||
        !window->tabifiedDockWidgets(tutorial).isEmpty() || !panelOnScreen(tutorial) ||
        !panelOnScreen(layers) || !(p.bottom() < t.top() && t.bottom() < l.top())) {
        failures << QStringLiteral("shell: the Tutorial (y %1 to %2) is not in a place of its own between "
                                   "Properties (to %3) and Layers (from %4), both on screen")
                        .arg(t.top())
                        .arg(t.bottom())
                        .arg(p.bottom())
                        .arg(l.top());
    }
    tutorial->setVisible(tutorialShown);
    settle();
}

// Windows > Falloff Panel shows the Properties panel with its Falloff section expanded and the
// focus in it (the Falloff panel's command and key, kept for its section).
void checkFalloffCommand(MainWindow* window, QStringList& notes, QStringList& failures) {
    QAction* falloff = window->hotkeys()->action(QStringLiteral("window.falloffPanel"));
    PropertiesDock* properties = window->propertiesDock();
    CollapsibleSection* section = properties->section(PropertiesDock::Section::Falloff);
    const bool expanded = section->isExpanded();
    section->setExpanded(false);
    if (falloff == nullptr) {
        failures << QStringLiteral("shell: no Windows > Falloff Panel command");
        return;
    }
    falloff->trigger();
    settle();
    QWidget* focus = QApplication::focusWidget();
    if (!section->isExpanded() || focus == nullptr || !properties->falloff()->isAncestorOf(focus)) {
        failures << QStringLiteral("shell: Falloff Panel left the section %1 and the focus on %2")
                        .arg(section->isExpanded() ? QStringLiteral("expanded") : QStringLiteral("collapsed"),
                             focus == nullptr ? QStringLiteral("nothing") : focus->objectName());
    } else {
        notes << QStringLiteral("shell: Falloff Panel expanded the Properties Falloff section, focus on %1")
                     .arg(QString::fromLatin1(focus->metaObject()->className()));
    }
    section->setExpanded(expanded);
    window->centralWidget()->setFocus(Qt::OtherFocusReason);
    // Scrolled back to the top, as the panel starts (the focus scrolled it to Falloff).
    if (auto* area = qobject_cast<QScrollArea*>(properties->widget())) {
        area->verticalScrollBar()->setValue(0);
    }
}

void checkWindowsMenu(MainWindow* window, QStringList& notes, QStringList& failures) {
    QMenu* windows = menuOf(window, "window.closePanel");
    QMenu* view = menuOf(window, "view.wireframe");
    if (windows == nullptr || view == nullptr || windows == view) {
        failures << QStringLiteral("shell: Close Panel is not in a Windows menu of its own");
        return;
    }
    int panels = 0;
    for (QAction* action : window->hotkeys()->actions()) {
        const QString id = action->objectName();
        if (!id.startsWith(QStringLiteral("window."))) {
            continue;
        }
        QMenu* menu = menuOf(window, id.toLatin1().constData());
        const bool inWindows =
            menu == windows || (menu != nullptr && windows->actions().contains(menu->menuAction()));
        if (!inWindows) {
            failures << QStringLiteral("shell: %1 is not in the Windows menu").arg(id);
        }
        // Falloff Panel shows a section of Properties, which has its own command too.
        panels += menu == windows && id != QStringLiteral("window.closePanel") &&
                          id != QStringLiteral("window.falloffPanel")
                      ? 1
                      : 0;
    }
    for (QAction* action : view->actions()) {
        if (action->objectName().startsWith(QStringLiteral("window."))) {
            failures << QStringLiteral("shell: %1 is still in the View menu").arg(action->objectName());
        }
    }
    // One command per panel (and Falloff Panel for Properties' Falloff section); the Tutorial
    // panel opens from Help > Start Tutorial.
    const int docks = static_cast<int>(window->findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly).size());
    notes << QStringLiteral("shell: Windows menu has %1 panel commands for %2 panels").arg(panels).arg(docks);
    if (panels != docks - 1) {
        failures << QStringLiteral(
                        "shell: the Windows menu has %1 panel commands for %2 panels (the Tutorial's "
                        "is in Help)")
                        .arg(panels)
                        .arg(docks);
    }
}

// S3's open question: at the default tray height, does the Stamps grid show a whole row of its
// tiles (None and the 11 stamps) without clipping? Measured at the size the installed app opens at
// on a 2560 x 1440 screen at 150 %, with the tray at the preset's height.
void checkStampsRow(MainWindow* window, QStringList& notes, QStringList& failures) {
    QDockWidget* stamps = dockNamed(window, "dock.stamps");
    if (stamps == nullptr) {
        failures << QStringLiteral("shell: no Stamps panel");
        return;
    }
    const QSize saved = window->size();
    const bool savedMaximised = window->isMaximized();
    if (savedMaximised) {
        window->showNormal();
        settle();
    }
    window->resize(1295, 919);
    settle();
    window->layoutPresets()->reset(); // the tray at its default height for this window
    settle();
    stamps->raise();
    settle();
    int whole = 0;
    int all = 0;
    int firstRowItems = 0;
    int firstRowWhole = 0;
    if (auto* view = stamps->findChild<QListView*>()) {
        all = view->model()->rowCount();
        const QRect viewport = view->viewport()->rect();
        const int firstTop = view->visualRect(view->model()->index(0, 0)).top();
        for (int row = 0; row < all; ++row) {
            const QRect item = view->visualRect(view->model()->index(row, 0));
            const bool inside = viewport.contains(item);
            whole += inside ? 1 : 0;
            if (item.top() == firstTop) {
                ++firstRowItems;
                firstRowWhole += inside ? 1 : 0;
            }
        }
        notes << QStringLiteral("shell: at 1295 x 919 the tool tray is %1 x %2 and the Stamps grid (%3 x %4) "
                                "has %5 of %6 tiles whole, its first row %7 of %8")
                     .arg(stamps->width())
                     .arg(stamps->height())
                     .arg(viewport.width())
                     .arg(viewport.height())
                     .arg(whole)
                     .arg(all)
                     .arg(firstRowWhole)
                     .arg(firstRowItems);
    }
    if (firstRowItems == 0 || firstRowWhole != firstRowItems) {
        failures << QStringLiteral("shell: at 1295 x 919 the Stamps grid does not show a whole first row "
                                   "(%1 of %2 tiles)")
                        .arg(firstRowWhole)
                        .arg(firstRowItems);
    }
    window->resize(saved);
    if (savedMaximised) {
        window->showMaximized();
    }
    settle();
}

void checkRoundTrip(MainWindow* window, QStringList& notes, QStringList& failures) {
    HotkeyManager* hotkeys = window->hotkeys();
    QAction* save = hotkeys->action(QStringLiteral("window.saveLayoutAsCustom"));
    QAction* reset = hotkeys->action(QStringLiteral("window.resetLayout"));
    QAction* custom = hotkeys->action(QStringLiteral("window.layoutCustom"));
    QAction* sculpting = hotkeys->action(QStringLiteral("window.layoutSculpting"));
    QDockWidget* objects = dockNamed(window, "dock.objects");
    if (save == nullptr || reset == nullptr || custom == nullptr || sculpting == nullptr ||
        objects == nullptr) {
        failures << QStringLiteral("shell: no Windows > Layout commands or no Objects panel");
        return;
    }
    // The user moves Objects to a left column and saves the layout.
    window->addDockWidget(Qt::LeftDockWidgetArea, objects);
    const bool tutorialRunning = window->tutorial()->active();
    window->tutorial()->dock()->show(); // saved open: restoring it must not leave a dead Tutorial panel
    settle();
    save->trigger();
    settle();
    const bool customChosen =
        window->layoutPresets()->chosen() == LayoutPresets::Preset::Custom && custom->isChecked();
    reset->trigger();
    settle();
    const Qt::DockWidgetArea afterReset = window->dockWidgetArea(objects);
    custom->trigger();
    settle();
    const Qt::DockWidgetArea afterCustom = window->dockWidgetArea(objects);
    if (!tutorialRunning && window->tutorial()->dock()->isVisibleTo(window)) {
        failures << QStringLiteral("shell: choosing Custom re-opened the Tutorial panel with no tutorial");
    }
    if (!customChosen) {
        failures << QStringLiteral("shell: Save Layout as Custom did not choose Custom");
    }
    if (afterReset != Qt::RightDockWidgetArea) {
        failures << QStringLiteral("shell: Reset Layout left Objects in area %1, not the right column")
                        .arg(static_cast<int>(afterReset));
    }
    if (afterCustom != Qt::LeftDockWidgetArea) {
        failures << QStringLiteral(
                        "shell: choosing Custom put Objects in area %1, not where it was saved (left)")
                        .arg(static_cast<int>(afterCustom));
    }

    // A saved layout from another version, or a damaged one, is refused: the choice stays.
    sculpting->trigger();
    settle();
    for (const QByteArray& bad :
         {window->saveState(LayoutPresets::kStateVersion + 1), QByteArray("not a layout")}) {
        appSettings().setValue(LayoutPresets::customKey(), bad);
        custom->trigger();
        settle();
        if (window->layoutPresets()->chosen() != LayoutPresets::Preset::Sculpting ||
            !sculpting->isChecked() || window->dockWidgetArea(objects) != Qt::RightDockWidgetArea) {
            failures << QStringLiteral("shell: an unreadable Custom layout (%1 bytes) was not refused")
                            .arg(bad.size());
        }
    }
    appSettings().remove(LayoutPresets::customKey()); // the test location's file as it was

    // A mode switch leaves a floating panel where the user put it.
    if (QDockWidget* camera = dockNamed(window, "dock.camera")) {
        camera->show();
        camera->setFloating(true);
        window->layoutPresets()->followMode(true);
        settle();
        if (!camera->isFloating()) {
            failures << QStringLiteral("shell: a switch to Paint Mode docked the floating Camera panel");
        }
        window->layoutPresets()->followMode(false);
        settle();
        camera->setFloating(false);
        camera->hide();
    }

    // The app starts in sculpt mode: a saved Painting layout restores as Sculpting, with the
    // Tutorial panel shut when no tutorial runs.
    {
        QSettings settings = appSettings();
        settings.setValue(LayoutPresets::presetKey(), QStringLiteral("painting"));
        settings.setValue(LayoutPresets::windowKey(), window->saveState(LayoutPresets::kStateVersion));
        window->tutorial()->dock()->show();
        window->layoutPresets()->restoreSaved();
        settle();
        if (window->layoutPresets()->chosen() != LayoutPresets::Preset::Sculpting ||
            !sculpting->isChecked()) {
            failures << QStringLiteral("shell: a saved Painting layout was not restored as Sculpting");
        }
        if (!tutorialRunning && window->tutorial()->dock()->isVisibleTo(window)) {
            failures << QStringLiteral(
                "shell: the restored window re-opened the Tutorial panel with no tutorial");
        }
        settings.remove(LayoutPresets::presetKey());
        settings.remove(LayoutPresets::windowKey());
    }
    notes << QStringLiteral(
        "shell: Save Layout as Custom, Reset Layout and Custom round-tripped a moved panel; "
        "another version's and a damaged layout were refused");
}

} // namespace

QStringList elidedDockTabs(QMainWindow* window) {
    QStringList elided;
    for (QTabBar* bar : window->findChildren<QTabBar*>(Qt::FindDirectChildrenOnly)) {
        if (!bar->isVisible()) {
            continue;
        }
        if (bar->elideMode() != Qt::ElideNone || !bar->usesScrollButtons()) {
            elided << QStringLiteral("a tab bar (%1) elides its labels or has no scroll buttons")
                          .arg(bar->tabText(0));
        }
        for (int i = 0; i < bar->count(); ++i) {
            const int needed = bar->fontMetrics().horizontalAdvance(bar->tabText(i));
            if (bar->tabRect(i).width() < needed) {
                elided << QStringLiteral("'%1' %2 px for %3 px of text")
                              .arg(bar->tabText(i))
                              .arg(bar->tabRect(i).width())
                              .arg(needed);
            }
        }
    }
    return elided;
}

void checkShellLayout(MainWindow* window, QStringList& notes, QStringList& failures) {
    checkTabsOnTop(window, notes, failures);
    checkArrangement(window, notes, failures);
    checkRightColumn(window, notes, failures);
    checkFalloffCommand(window, notes, failures);
    checkWindowsMenu(window, notes, failures);
    // Whole tab labels at a common laptop size (the narrow windows: layout_checks.h).
    {
        const QSize saved = window->size();
        window->resize(1366, 768);
        settle();
        const QStringList elided = elidedDockTabs(window);
        for (const QString& tab : elided) {
            failures << QStringLiteral("shell: at 1366 x 768 the dock tab %1").arg(tab);
        }
        notes << QStringLiteral("shell: at 1366 x 768 (window %1 x %2) %3 dock tab labels elided")
                     .arg(window->width())
                     .arg(window->height())
                     .arg(elided.size());
        window->resize(saved);
        settle();
    }
    checkStampsRow(window, notes, failures);
    checkRoundTrip(window, notes, failures);
    window->layoutPresets()->reset(); // the Sculpting preset, for the checks after these
    settle();
}

void checkToolTiles(MainWindow* window, const QString& outputDirectory, const QString& scheme,
                    QStringList& notes, QStringList& failures) {
    const QString where = QStringLiteral("tool tiles (%1)").arg(scheme);
    struct Tray {
        const char* dock;
        int tiles;
        QString file;
    };
    // The tray tab in front now, to bring it back after the other has been looked at.
    QDockWidget* front = nullptr;
    for (const char* name : {"dock.sculptTools", "dock.paintTools", "dock.stamps", "dock.stencils",
                             "dock.brushPresets", "dock.material"}) {
        QDockWidget* dock = dockNamed(window, name);
        if (front == nullptr && dock != nullptr && panelOnScreen(dock)) {
            front = dock;
        }
    }
    const Tray trays[] = {{"dock.sculptTools", 18, QStringLiteral("tray_sculpt_%1.png")},
                          {"dock.paintTools", 7, QStringLiteral("tray_paint_%1.png")}};
    for (const Tray& tray : trays) {
        QDockWidget* dock = dockNamed(window, tray.dock);
        if (dock == nullptr) {
            failures << QStringLiteral("%1: no %2").arg(where, QString::fromLatin1(tray.dock));
            continue;
        }
        dock->raise();
        settle();
        const QList<ToolTile*> tiles = dock->findChildren<ToolTile*>();
        int withImage = 0;
        int checkedTiles = 0;
        int withHotkeyTip = 0;
        for (ToolTile* tile : tiles) {
            const bool isCommand = tile->defaultAction()->objectName() == QStringLiteral("paint.mode");
            withImage += tile->hasThumbnail() ? 1 : 0;
            if (!tile->hasThumbnail() && !isCommand) {
                failures
                    << QStringLiteral("%1: '%2' has no thumbnail loaded").arg(where, tile->accessibleName());
            }
            // The tip: name, the hotkey as it is now (here after a remap and back), one line.
            QAction* action = tile->defaultAction();
            const QKeySequence saved = action->shortcut();
            const QKeySequence remapped(QStringLiteral("Ctrl+Alt+Shift+F9"));
            action->setShortcut(remapped);
            QCoreApplication::processEvents();
            const QString tip = tile->toolTip();
            action->setShortcut(saved);
            QCoreApplication::processEvents();
            const bool tipOk = tip.contains(remapped.toString(QKeySequence::NativeText)) &&
                               tip.contains(tile->accessibleName()) && tip.contains(QLatin1Char('\n')) &&
                               tile->toolTip().contains(saved.toString(QKeySequence::NativeText));
            withHotkeyTip += tipOk ? 1 : 0;
            if (!tipOk) {
                failures
                    << QStringLiteral("%1: '%2' tooltip is '%3'").arg(where, tile->accessibleName(), tip);
            }
            if (tile->focusPolicy() != Qt::StrongFocus || tile->accessibleName().isEmpty()) {
                failures << QStringLiteral("%1: '%2' is not a Tab stop with a name").arg(where, tile->text());
            }
            checkedTiles += tile->isChecked() ? 1 : 0;
        }
        notes << QStringLiteral("%1: %2 has %3 tiles (%6 x %7 each, tray %8 x %9), %4 with an image, %5 with "
                                "a live-hotkey tooltip")
                     .arg(where, QString::fromLatin1(tray.dock))
                     .arg(tiles.size())
                     .arg(withImage)
                     .arg(withHotkeyTip)
                     .arg(tiles.isEmpty() ? 0 : tiles.first()->width())
                     .arg(tiles.isEmpty() ? 0 : tiles.first()->height())
                     .arg(dock->width())
                     .arg(dock->height());
        if (tiles.size() != tray.tiles || withHotkeyTip != tiles.size()) {
            failures << QStringLiteral("%1: %2 has %3 tiles (want %4), %5 with a tooltip naming the hotkey")
                            .arg(where, QString::fromLatin1(tray.dock))
                            .arg(tiles.size())
                            .arg(tray.tiles)
                            .arg(withHotkeyTip);
        }
        if (!outputDirectory.isEmpty()) {
            dock->grab().save(QDir(outputDirectory).filePath(tray.file.arg(scheme)));
        }

        // The active tile as drawn: its border against the window and the tint, the label on it.
        for (ToolTile* tile : tiles) {
            if (!tile->isChecked() || tile->defaultAction()->objectName() == QStringLiteral("paint.mode")) {
                continue;
            }
            const QPixmap pixmap = tile->grab();
            const QImage image = pixmap.toImage();
            const double ratio = pixmap.devicePixelRatio();
            const auto at = [&](int x, int y) {
                return QColor(image.pixel(static_cast<int>(x * ratio), static_cast<int>(y * ratio)));
            };
            const QColor border = at(0, tile->height() / 2);
            const QColor tint = at(ToolTile::kImageSize / 8 + 2, tile->height() - 3);
            const QColor outside = tile->palette().color(QPalette::Window);
            const QColor text = tile->palette().color(QPalette::WindowText);
            const double borderOnWindow = contrastRatio(border, outside);
            const double borderOnTint = contrastRatio(border, tint);
            const double textOnTint = contrastRatio(text, tint);
            notes << QStringLiteral(
                         "%1: active %2 border %3 on window %4 = %5:1, on tint %6 = %7:1, text on tint "
                         "%8:1")
                         .arg(where, tile->accessibleName(), border.name(), outside.name())
                         .arg(borderOnWindow, 0, 'f', 2)
                         .arg(tint.name())
                         .arg(borderOnTint, 0, 'f', 2)
                         .arg(textOnTint, 0, 'f', 2);
            if (borderOnWindow < 3.0 || borderOnTint < 3.0 || textOnTint < 4.5) {
                failures
                    << QStringLiteral("%1: the active tile needs a 3:1 border and 4.5:1 text").arg(where);
            }
            break;
        }
        if (checkedTiles != 1 && std::string_view(tray.dock) == "dock.sculptTools") {
            failures << QStringLiteral("%1: %2 tiles are active, not 1").arg(where).arg(checkedTiles);
        }
    }

    if (front != nullptr) {
        front->raise();
        settle();
    }

    // A tile whose image is missing is a text-only tile of the same size, not blank, no crash.
    QAction missingAction(QStringLiteral("Missing"));
    missingAction.setStatusTip(QStringLiteral("A line"));
    ToolTile missing(&missingAction, QStringLiteral("no/such/image.png"), nullptr);
    ToolTile reference(&missingAction, QString(), nullptr);
    if (missing.hasThumbnail() || missing.sizeHint() != reference.sizeHint() || missing.toolTip().isEmpty()) {
        failures << QStringLiteral("%1: a tile with a missing image is not the text-only tile").arg(where);
    }
}

} // namespace cumadh::app
