#include "app/layout_presets.h"

#include "app/app_settings.h"
#include "app/main_window.h"

#include <QAction>
#include <QActionGroup>
#include <QByteArray>
#include <QDockWidget>
#include <QMainWindow>
#include <QMenu>
#include <QSettings>
#include <QTabBar>
#include <QTimer>

#include <algorithm>
namespace cumadh::app {
namespace {

// The tool tray's height in the built-in presets, its tab bar included, as a share of the
// window's height.
constexpr int kTrayPercent = 28;
// The right column's width in the built-in presets (Properties' sliders and labels whole), as
// far as the viewport's share (MainWindow::fitDocksToWidth) allows.
constexpr int kColumnWidth = 340;
// At most this share of a narrower window's width (217 px at 640 wide: the Tutorial's buttons whole).
constexpr int kColumnPercent = 34;
constexpr int kViewportPercent = 45; // as fitDocksToWidth
// The right column's shares, top to bottom: Properties and the tab group; with the Tutorial
// shown, Properties, the Tutorial and the tab group.
constexpr int kPropertiesPercent = 55;
constexpr int kPropertiesWithTutorialPercent = 35;
constexpr int kTutorialPercent = 32;

const char* presetName(LayoutPresets::Preset preset) {
    switch (preset) {
    case LayoutPresets::Preset::Sculpting: return "sculpting";
    case LayoutPresets::Preset::Painting: return "painting";
    case LayoutPresets::Preset::Custom: return "custom";
    }
    return "sculpting";
}

LayoutPresets::Preset presetFromName(const QString& name) {
    if (name == QLatin1String(presetName(LayoutPresets::Preset::Painting))) {
        return LayoutPresets::Preset::Painting;
    }
    if (name == QLatin1String(presetName(LayoutPresets::Preset::Custom))) {
        return LayoutPresets::Preset::Custom;
    }
    return LayoutPresets::Preset::Sculpting; // also for an unknown or missing name
}

} // namespace

std::vector<QDockWidget*> LayoutPresets::Docks::tray() const {
    return {sculptTools, paintTools, stamps, stencils, brushPresets, material};
}

std::vector<QDockWidget*> LayoutPresets::Docks::column() const {
    return {layers, paintLayers, objects, camera, lights, viewportFilters, uvLayout, tablet};
}

QString LayoutPresets::presetKey() { return QStringLiteral("layout/preset"); }
QString LayoutPresets::customKey() { return QStringLiteral("layout/custom"); }
QString LayoutPresets::windowKey() { return QStringLiteral("layout/window"); }

LayoutPresets::LayoutPresets(QMainWindow* window, const Docks& docks)
    : QObject(window), m_window(window), m_docks(docks) {
    arrange(Preset::Sculpting, true);
    // The Tutorial opening or closing shares the right column out again, once the main window's
    // layout has placed it.
    connect(m_docks.tutorial, &QDockWidget::visibilityChanged, this,
            [this] { QTimer::singleShot(0, this, &LayoutPresets::balanceColumn); });
}

void LayoutPresets::addCommands(QMenu* windowsMenu, const CommandFactory& addCommand) {
    QMenu* layout = windowsMenu->addMenu(tr("L&ayout"));
    m_group = new QActionGroup(this); // exclusive: one preset is chosen
    struct Choice {
        Preset preset;
        const char* id;
        QString text;
        QString tip;
    };
    const Choice choices[] = {
        {Preset::Sculpting, "window.layoutSculpting", tr("&Sculpting"),
         tr("Arrange the panels for sculpting: Sculpt Tools and Layers in front")},
        {Preset::Painting, "window.layoutPainting", tr("&Painting"),
         tr("Arrange the panels for painting: Paint Tools, Material and Paint Layers")},
        {Preset::Custom, "window.layoutCustom", tr("C&ustom"),
         tr("Arrange the panels as you last saved them with Save Layout as Custom")},
    };
    for (const Choice& choice : choices) {
        QAction* action =
            addCommand(layout, QString::fromLatin1(choice.id), choice.text, QString(), choice.tip);
        action->setCheckable(true);
        m_group->addAction(action);
        connect(action, &QAction::triggered, this, [this, preset = choice.preset] { choose(preset); });
        m_actions[static_cast<int>(choice.preset)] = action;
    }
    layout->addSeparator();
    QAction* save =
        addCommand(layout, QStringLiteral("window.saveLayoutAsCustom"), tr("Sa&ve Layout as Custom"),
                   QString(), tr("Keep the panels as they are now as the Custom layout"));
    connect(save, &QAction::triggered, this, &LayoutPresets::saveCustom);
    QAction* reset =
        addCommand(layout, QStringLiteral("window.resetLayout"), tr("&Reset Layout"), QString(),
                   tr("Put the panels back as the chosen layout has them (Sculpting for Custom)"));
    connect(reset, &QAction::triggered, this, &LayoutPresets::reset);
    syncActions();
}

void LayoutPresets::arrange(Preset preset, bool closeOthers) {
    const bool painting = preset == Preset::Painting;
    // The right column's width now, before re-docking moves its panels.
    const bool inColumn = !m_docks.properties->isFloating() && m_docks.properties->isVisible() &&
                          m_window->dockWidgetArea(m_docks.properties) == Qt::RightDockWidgetArea;
    const int columnBefore = inColumn ? m_docks.properties->width() : 0;
    const auto place = [this, closeOthers](Qt::DockWidgetArea area, std::vector<QDockWidget*> group) {
        if (closeOthers) {
            for (QDockWidget* dock : group) {
                dock->setFloating(false);
            }
        } else {
            // A mode switch leaves floating panels where the user put them.
            group.erase(std::remove_if(group.begin(), group.end(),
                                       [](const QDockWidget* dock) { return dock->isFloating(); }),
                        group.end());
            if (group.empty()) {
                return;
            }
        }
        // addDockWidget moves a dock that is docked elsewhere; tabifyDockWidget then moves each of
        // the others into its tab group, in tab order. (The tab bars of the groups this breaks up
        // are retired with deleteLater, so they go when the event loop next runs.)
        m_window->addDockWidget(area, group.front());
        for (std::size_t i = 1; i < group.size(); ++i) {
            m_window->tabifyDockWidget(group.front(), group[i]);
        }
    };
    place(Qt::BottomDockWidgetArea, m_docks.tray());
    // The right column top to bottom: Properties, then the tab group (each addDockWidget into an
    // area puts the dock last in it), then the Tutorial split in between, under Properties.
    place(Qt::RightDockWidgetArea, {m_docks.properties});
    place(Qt::RightDockWidgetArea, m_docks.column());
    if (closeOthers) {
        m_docks.tutorial->setFloating(false);
    }
    if (!m_docks.properties->isFloating() && !m_docks.tutorial->isFloating()) {
        m_window->splitDockWidget(m_docks.properties, m_docks.tutorial, Qt::Vertical);
    }

    // The preset's own panels are always open.
    for (QDockWidget* dock :
         {m_docks.sculptTools, m_docks.paintTools, m_docks.stamps, m_docks.stencils, m_docks.brushPresets,
          m_docks.properties, m_docks.layers, m_docks.paintLayers, m_docks.objects}) {
        dock->show();
    }
    if (painting) {
        m_docks.material->show();
    } else if (closeOthers) {
        m_docks.material->hide();
    }
    if (closeOthers) {
        for (QDockWidget* dock :
             {m_docks.camera, m_docks.lights, m_docks.viewportFilters, m_docks.uvLayout, m_docks.tablet}) {
            dock->hide();
        }
    }
    QDockWidget* frontTray = painting ? m_docks.paintTools : m_docks.sculptTools;
    frontTray->raise();
    (painting ? m_docks.paintLayers : m_docks.layers)->raise();
    // The right column at its preset width (a mode switch keeps a column the user widened), so a
    // column squeezed for a narrow window comes back when the window is wide again.
    const int column = closeOthers ? kColumnWidth : std::max(kColumnWidth, columnBefore);
    fitTrayAndColumn(frontTray, column);
    // Again once the main window has laid the re-docked panels out: until then the trays' least
    // heights and the tab bar's place are those of the places the panels passed through.
    QTimer::singleShot(0, this, [this, frontTray, column, arrangement = ++m_arrangement] {
        if (arrangement == m_arrangement && m_chosen != Preset::Custom) {
            fitTrayAndColumn(frontTray, column);
        }
    });
    balanceColumn();
}

void LayoutPresets::fitTrayAndColumn(QDockWidget* frontTray, int column) {
    if (frontTray->isFloating() || m_window->dockWidgetArea(frontTray) != Qt::BottomDockWidgetArea ||
        m_docks.properties->isFloating() ||
        m_window->dockWidgetArea(m_docks.properties) != Qt::RightDockWidgetArea) {
        return;
    }
    // The tray as short as its brushes and first settings need, so the viewport keeps most of the
    // height: about a quarter of the window with its tab bar, never less than the tray's least
    // height. The same in both presets, so Paint Mode does not move the viewport's bottom edge.
    int chrome = frontTray->geometry().top() - m_window->centralWidget()->geometry().bottom() - 1;
    if (chrome <= 0 || chrome > frontTray->height()) { // not laid out yet: the tab bar's own height
        chrome = 0;
        for (const QTabBar* tabs : m_window->findChildren<QTabBar*>(Qt::FindDirectChildrenOnly)) {
            if (tabs->count() > 1 && tabs->tabText(0) == m_docks.sculptTools->windowTitle()) {
                chrome = std::max(chrome, tabs->sizeHint().height());
            }
        }
    }
    const int trayHeight =
        std::max(frontTray->minimumSizeHint().height(), m_window->height() * kTrayPercent / 100 - chrome);
    m_window->resizeDocks({frontTray}, {trayHeight}, Qt::Vertical);
    // Never so wide that the viewport loses its share (MainWindow::fitDocksToWidth), nor narrower
    // than Properties' least width.
    const int width = m_window->width();
    const int widest = width - std::max(MainWindow::kMinimumViewportWidth, width * kViewportPercent / 100);
    m_window->resizeDocks({m_docks.properties},
                          {std::max(m_docks.properties->minimumSizeHint().width(),
                                    std::min({column, widest, width * kColumnPercent / 100}))},
                          Qt::Horizontal);
}

void LayoutPresets::balanceColumn() {
    // Properties takes the larger part of the right column: it holds the most controls. Only
    // while all three are docked there (not in a Custom layout that moved them).
    for (QDockWidget* dock : {m_docks.properties, m_docks.tutorial, m_docks.layers}) {
        if (dock->isFloating() || m_window->dockWidgetArea(dock) != Qt::RightDockWidgetArea) {
            return;
        }
    }
    const int column = m_window->height();
    if (m_docks.tutorial->isVisibleTo(m_window)) {
        const int rest = 100 - kPropertiesWithTutorialPercent - kTutorialPercent;
        m_window->resizeDocks({m_docks.properties, m_docks.tutorial, m_docks.layers},
                              {column * kPropertiesWithTutorialPercent / 100, column * kTutorialPercent / 100,
                               column * rest / 100},
                              Qt::Vertical);
    } else {
        m_window->resizeDocks({m_docks.properties, m_docks.layers},
                              {column * kPropertiesPercent / 100, column * (100 - kPropertiesPercent) / 100},
                              Qt::Vertical);
    }
}

void LayoutPresets::choose(Preset preset) {
    if (preset == Preset::Custom) {
        if (!restoreCustom()) {
            emit message(tr("There is no saved Custom layout. Arrange the panels, then choose Windows > "
                            "Layout > Save Layout as Custom."));
            syncActions(); // the earlier choice stays checked
            return;
        }
    } else {
        arrange(preset, true);
    }
    m_chosen = preset;
    syncActions();
}

bool LayoutPresets::restoreCustom() {
    ++m_arrangement; // a fit still pending from a preset is not for this layout
    const QByteArray state = appSettings().value(customKey()).toByteArray();
    if (state.isEmpty() || !m_window->restoreState(state, kStateVersion)) {
        return false;
    }
    hideIdleTutorial();
    return true;
}

void LayoutPresets::hideIdleTutorial() {
    if (!m_tutorialRunning || !m_tutorialRunning()) {
        m_docks.tutorial->hide();
    }
}

void LayoutPresets::saveCustom() {
    QSettings settings = appSettings();
    settings.setValue(customKey(), m_window->saveState(kStateVersion));
    settings.sync();
    m_chosen = Preset::Custom;
    syncActions();
    emit message(settings.status() == QSettings::NoError
                     ? tr("Saved the panels' arrangement as the Custom layout")
                     : tr("The Custom layout could not be saved to the preferences file"));
}

void LayoutPresets::reset() {
    arrange(m_chosen == Preset::Painting ? Preset::Painting : Preset::Sculpting, true);
}

void LayoutPresets::followMode(bool painting) {
    if (m_chosen == Preset::Custom) {
        return; // the user's own arrangement is left alone
    }
    m_chosen = painting ? Preset::Painting : Preset::Sculpting;
    arrange(m_chosen, false); // panels the user opened stay open
    syncActions();
}

void LayoutPresets::restoreSaved() {
    m_persist = true;
    const QSettings settings = appSettings();
    m_chosen = presetFromName(settings.value(presetKey()).toString());
    // The app starts in sculpt mode, so a saved Painting is Sculpting now (Custom stays Custom).
    const bool wasPainting = m_chosen == Preset::Painting;
    if (wasPainting) {
        m_chosen = Preset::Sculpting;
    }
    if (m_chosen == Preset::Custom && settings.value(customKey()).toByteArray().isEmpty()) {
        m_chosen = Preset::Sculpting;
    }
    const QByteArray last = settings.value(windowKey()).toByteArray();
    ++m_arrangement; // the constructor's pending fit is not for a restored window
    // restoreState refuses another version's or a damaged blob; the window is then (re)arranged
    // as the Sculpting preset, never left half restored.
    if (!last.isEmpty() && m_window->restoreState(last, kStateVersion)) {
        hideIdleTutorial();
        if (wasPainting) { // the window was saved in paint mode: the sculpt panels come to the front
            m_docks.sculptTools->raise();
            m_docks.layers->raise();
        }
    } else {
        arrange(Preset::Sculpting, true);
        if (m_chosen == Preset::Custom && !restoreCustom()) {
            m_chosen = Preset::Sculpting;
            arrange(Preset::Sculpting, true);
        }
    }
    syncActions();
}

void LayoutPresets::saveOnQuit() const {
    if (!m_persist) {
        return; // a scripted run: nothing it did is remembered
    }
    QSettings settings = appSettings();
    settings.setValue(presetKey(), QString::fromLatin1(presetName(m_chosen)));
    settings.setValue(windowKey(), m_window->saveState(kStateVersion));
}

void LayoutPresets::syncActions() {
    if (QAction* action = m_actions[static_cast<int>(m_chosen)]) {
        action->setChecked(true);
    }
}

} // namespace cumadh::app
