// The main window's stamps, stencils and brush presets (MUDBOX_PARITY §5, §8 Q and S;
// PRD M3 "stamp library panel", "stencil library panel", "Brush presets"), the Properties panel
// (§1, properties_dock.h), the Windows menu's panel commands and the dock arrangement
// (main_window.h, layout_presets.h).

#include "app/alpha_shelf.h"
#include "app/brush_dock.h"
#include "app/brush_presets.h"
#include "app/camera_dock.h"
#include "app/dock_panels.h"
#include "app/help/tutorial_controller.h"
#include "app/help/tutorial_dock.h"
#include "app/hotkeys.h"
#include "app/layers_dock.h"
#include "app/layout_presets.h"
#include "app/library_popup.h"
#include "app/library_view.h"
#include "app/lights_dock.h"
#include "app/main_window.h"
#include "app/material_dock.h"
#include "app/objects_dock.h"
#include "app/paint_layers_dock.h"
#include "app/paint_tools_dock.h"
#include "app/preferences/app_preferences.h"
#include "app/preset_dock.h"
#include "app/properties/brush_section.h"
#include "app/properties/stamp_section.h"
#include "app/properties/stencil_section.h"
#include "app/properties_dock.h"
#include "app/stamp_dock.h"
#include "app/stencil_controller.h"
#include "app/stencil_dock.h"
#include "app/stroke_controller.h"
#include "app/tablet_dock.h"
#include "app/uv_layout_dock.h"
#include "app/viewport_filters_dock.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QToolButton>

#include <optional>

namespace cumadh::app {
namespace {

QString userFolder(const QString& name) {
    return QDir(configDirectory()).filePath(name); // honours --profile
}

} // namespace

void MainWindow::createAlphaPanels(QMenu* sculptMenu) {
    const QDir assets(defaultAssetsDirectory());
    m_stamps = new AlphaShelf(sculpt::AlphaKind::Stamp, assets.filePath(QStringLiteral("stamps")),
                              userFolder(QStringLiteral("stamps")), this);
    m_stencils = new AlphaShelf(sculpt::AlphaKind::Stencil, assets.filePath(QStringLiteral("stencils")),
                                userFolder(QStringLiteral("stencils")), this);
    m_stencil = new StencilController(m_viewport, m_stencils, this);
    m_strokes->setAlphaSources(m_stamps, m_stencil);
    const auto showMessage = [this](const QString& text) { statusBar()->showMessage(text, 10'000); };
    connect(m_stencil, &StencilController::message, this, showMessage);

    // §8: Q shows or hides the stencil; S held with a drag moves, turns or scales it.
    sculptMenu->addSeparator();
    QMenu* stencilMenu = sculptMenu->addMenu(tr("Stencil"));
    QAction* show =
        addCommand(stencilMenu, QStringLiteral("stencil.show"), tr("Show Stencil"), QStringLiteral("Q"),
                   tr("Show or hide the stencil; a hidden stencil does not act"));
    show->setCheckable(true);
    show->setChecked(m_stencil->visible());
    connect(show, &QAction::toggled, m_stencil, &StencilController::setVisible);
    connect(m_stencil, &StencilController::changed, show,
            [this, show] { show->setChecked(m_stencil->visible()); });
    QAction* transform = addCommand(
        stencilMenu, QStringLiteral("stencil.transform"), tr("Transform Stencil"), QStringLiteral("S"),
        tr("Hold and drag in the viewport: left button moves the stencil, middle turns it, right scales "
           "it"));
    m_stencil->setTransformAction(transform);
    QAction* fit = addCommand(stencilMenu, QStringLiteral("stencil.fit"), tr("Fit Stencil to View"),
                              QString(), tr("Show the whole stencil, centred and unrotated"));
    connect(fit, &QAction::triggered, m_stencil, &StencilController::fitToView);

    m_brushPresets = new BrushPresets(BrushPresets::defaultFolder(), this);
    QString error;
    if (!m_brushPresets->load(&error)) {
        statusBar()->showMessage(tr("Your brush presets could not be read: %1").arg(error), 10'000);
    }

    m_stampDock = new StampDock(m_strokes, m_stamps, this);
    m_showStencilAction = show;
    m_transformStencilAction = transform;
    m_stencilDock = new StencilDock(m_stencil, m_stencils, this);
    m_presetDock = new PresetDock(m_brushPresets, m_strokes, this);
    connect(m_presetDock, &PresetDock::message, this, showMessage);

    // Favourites in the libraries (library_view.h): one remappable command, in the Edit menu
    // (createMenus puts it there), that acts on the focused library's current item; the popups add
    // it to their own window. It is enabled only while a library has the keyboard focus; a menu or
    // the menu bar taking the focus to show it leaves it as it was.
    m_favouriteAction = new QAction(tr("Add to or Remove from &Favourites"), this);
    m_favouriteAction->setObjectName(QStringLiteral("library.toggleFavourite"));
    m_favouriteAction->setStatusTip(tr(
        "In a stamp, stencil or brush preset library: put the current item in Favourites, or take it out"));
    m_hotkeys->registerAction(m_favouriteAction, QStringLiteral("Ctrl+D"));
    m_favouriteAction->setEnabled(false);
    connect(qApp, &QApplication::focusChanged, m_favouriteAction, [this](QWidget*, QWidget* now) {
        if (qobject_cast<QMenu*>(now) != nullptr || qobject_cast<QMenuBar*>(now) != nullptr) {
            return;
        }
        m_favouriteAction->setEnabled(LibraryView::of(now) != nullptr);
    });
    connect(m_favouriteAction, &QAction::triggered, this, [] {
        if (LibraryView* library = LibraryView::of(QApplication::focusWidget())) {
            library->toggleFavourite();
        }
    });
    for (LibraryView* library : {m_stampDock->library(), m_stencilDock->library(), m_presetDock->library()}) {
        library->setFavouriteAction(m_favouriteAction);
    }
    for (QDockWidget* dock :
         {static_cast<QDockWidget*>(m_stampDock), static_cast<QDockWidget*>(m_stencilDock),
          static_cast<QDockWidget*>(m_presetDock)}) {
        addDockWidget(Qt::BottomDockWidgetArea, dock); // in the tool tray (layout_presets.h)
    }
}

void MainWindow::createPropertiesPanel() {
    // MUDBOX_PARITY §1 "Properties (right)": the active tool's settings, top of the right column.
    PropertiesDock::Sources sources;
    sources.strokes = m_strokes;
    sources.paint = m_paint;
    sources.stamps = m_stamps;
    sources.stencils = m_stencils;
    sources.presets = m_brushPresets;
    sources.stencil = m_stencil;
    sources.showStencil = m_showStencilAction;
    sources.transformStencil = m_transformStencilAction;
    sources.setUpChannel = m_setUpChannelAction;
    sources.mirror = m_symmetryPanel;
    m_propertiesDock = new PropertiesDock(sources, this);
    addDockWidget(Qt::RightDockWidgetArea, m_propertiesDock);
    connect(m_propertiesDock, &PropertiesDock::chooseStampRequested, this,
            [this] { chooseAlpha(sculpt::AlphaKind::Stamp); });
    connect(m_propertiesDock, &PropertiesDock::chooseStencilRequested, this,
            [this] { chooseAlpha(sculpt::AlphaKind::Stencil); });
    connect(m_propertiesDock, &PropertiesDock::choosePresetRequested, this, &MainWindow::choosePreset);
}

void MainWindow::chooseAlpha(sculpt::AlphaKind kind, QWidget* anchor) {
    // The library at the thumbnail button (MUDBOX_PARITY §5 library panels; ui-overhaul.md option
    // A); the tray panel stays the full browser (Show in Tray).
    if (kind == sculpt::AlphaKind::Stamp) {
        LibraryPopup* popup =
            openLibraryPopup(*m_stampDock->library(), m_stampDock, tr("Choose a Stamp"),
                             anchor != nullptr ? anchor : m_propertiesDock->stamp()->stampButton());
        connect(popup, &LibraryPopup::chosen, m_stampDock, &StampDock::choose);
    } else {
        LibraryPopup* popup =
            openLibraryPopup(*m_stencilDock->library(), m_stencilDock, tr("Choose a Stencil"),
                             anchor != nullptr ? anchor : m_propertiesDock->stencil()->stencilButton());
        connect(popup, &LibraryPopup::chosen, m_stencilDock, &StencilDock::choose);
    }
}

void MainWindow::choosePreset() {
    LibraryPopup* popup =
        openLibraryPopup(*m_presetDock->library(), m_presetDock, tr("Choose a Brush Preset"),
                         m_propertiesDock->brush()->presetButton());
    connect(popup, &LibraryPopup::chosen, m_presetDock, &PresetDock::load);
}

LibraryPopup* MainWindow::openLibraryPopup(const LibraryView& source, QDockWidget* dock, const QString& title,
                                           QWidget* anchor) {
    auto* popup = new LibraryPopup(source, title, anchor);
    connect(popup, &LibraryPopup::showInTrayRequested, dock, [dock] { showPanel(dock); });
    popup->open();
    return popup;
}

void MainWindow::addPanelCommands(QMenu* windowsMenu) {
    struct Panel {
        QDockWidget* dock;
        const char* id; // unchanged from the toggles these replace: saved hotkeys still apply
        QString text;
        QString tip;
        const char* shortcut;
        // A section of the panel to expand and focus instead of its first control.
        std::optional<PropertiesDock::Section> section = std::nullopt;
    };
    const Panel panels[] = {
        // MUDBOX_PARITY §11: the objects in the scene, with their visibility.
        {m_objectsDock, "window.objectsPanel", tr("Object&s Panel"),
         tr("Show the list of objects and their visibility, and move the keyboard focus to it"), ""},
        {m_layersDock, "window.layersPanel", tr("La&yers Panel"),
         tr("Show the sculpt layers of the shown level, and move the keyboard focus to them"), ""},
        // MUDBOX_PARITY §1 Properties: every setting of the active brush.
        {m_propertiesDock, "window.propertiesPanel", tr("P&roperties Panel"),
         tr("Show the active brush's settings, and move the keyboard focus to them"), ""},
        {m_brushDock, "window.sculptToolsPanel", tr("Sculpt Too&ls Panel"),
         tr("Show the sculpt brushes, and move the keyboard focus to them"), ""},
        // PRD M4, MUDBOX_PARITY §1 Paint Tools tray, §7 and §9: painting and paint layers.
        {m_paintToolsDock, "window.paintToolsPanel", tr("Paint Tools Panel"),
         tr("Show the paint brushes and Paint Mode, and move the keyboard focus to them"), ""},
        {m_paintLayersDock, "window.paintLayersPanel", tr("Paint Layers Panel"),
         tr("Show the paint layers of the current channel, and move the keyboard focus to them"), ""},
        // MUDBOX_PARITY §4: the curves are the Properties panel's Falloff section now; the command
        // keeps its id (and any key the user gave it) and shows that section, focused.
        {m_propertiesDock, "window.falloffPanel", tr("Falloff Pa&nel"),
         tr("Show the current brush's falloff and pressure curves, and move the keyboard focus to them"), "",
         PropertiesDock::Section::Falloff},
        {m_stampDock, "window.stampsPanel", tr("Stamps Panel"),
         tr("Show the stamp library, and move the keyboard focus to it"), ""},
        {m_stencilDock, "window.stencilsPanel", tr("Stencils Panel"),
         tr("Show the stencil library, and move the keyboard focus to it"), ""},
        {m_presetDock, "window.brushPresetsPanel", tr("Brush Presets Panel"),
         tr("Show the brush presets, and move the keyboard focus to them"), ""},
        // PRD M4, MUDBOX_PARITY §9 and §10: the current object's material, the lights.
        {m_materialDock, "window.materialPanel", tr("&Material Panel"),
         tr("Show the current object's material channels, and move the keyboard focus to them"), ""},
        {m_lightsDock, "window.lightsPanel", tr("Lig&hts Panel"),
         tr("Show the lights, the environment and the exposure, and move the keyboard focus to them"), ""},
        // MUDBOX_PARITY §1 Viewport Filters, §10: shading, matcaps, wireframe, AO and cavity.
        {m_viewportFiltersDock, "window.viewportFiltersPanel", tr("&Viewport Filters Panel"),
         tr("Show the shading, matcap and viewport filter settings, and move the keyboard focus to them"),
         ""},
        // PRD M5: the current object's UVs over their UDIM tiles (view only).
        {m_uvLayoutDock, "window.uvLayoutPanel", tr("UV Layout Panel"),
         tr("Show the current object's UV layout and its UDIM tiles, and move the keyboard focus to it"), ""},
        {m_cameraDock, "window.cameraPanel", tr("&Camera Panel"),
         tr("Show the camera properties and bookmarks, and move the keyboard focus to them"), ""},
        // PRD M1 tablet input: pressure and tilt shown live.
        {m_tabletDock, "window.tabletDiagnostics", tr("&Tablet Diagnostics"),
         tr("Show live pen pressure, tilt and event rate, and move the keyboard focus there"),
         "Ctrl+Shift+T"},
    };
    for (const Panel& panel : panels) {
        QAction* action = addCommand(windowsMenu, QString::fromLatin1(panel.id), panel.text,
                                     QString::fromLatin1(panel.shortcut), panel.tip);
        QDockWidget* dock = panel.dock;
        if (const std::optional<PropertiesDock::Section> section = panel.section) {
            connect(action, &QAction::triggered, dock, [this, dock, section] {
                showPanel(dock);
                m_propertiesDock->focusSection(*section);
            });
        } else {
            connect(action, &QAction::triggered, dock, [dock] { showPanel(dock); });
        }
    }
    QAction* close = addCommand(windowsMenu, QStringLiteral("window.closePanel"), tr("Clos&e Panel"),
                                QString(), tr("Close the panel that has the keyboard focus"));
    connect(close, &QAction::triggered, this, [this] { closeFocusedPanel(this); });
}

void MainWindow::arrangeDocks() {
    // MUDBOX_PARITY §1 tool trays at the bottom and layout presets (layout_presets.h): the
    // Sculpting preset now; main.cpp restores the user's saved layout in normal runs. Material,
    // Lights, Viewport Filters, UV Layout and Camera start closed and open from the Windows menu in their
    // place (paint mode or lit shading opens Material and Lights; Auto UV brings UV Layout forward).
    LayoutPresets::Docks docks;
    docks.sculptTools = m_brushDock;
    docks.paintTools = m_paintToolsDock;
    docks.stamps = m_stampDock;
    docks.stencils = m_stencilDock;
    docks.brushPresets = m_presetDock;
    docks.material = m_materialDock;
    docks.properties = m_propertiesDock;
    docks.layers = m_layersDock;
    docks.paintLayers = m_paintLayersDock;
    docks.objects = m_objectsDock;
    docks.tutorial = m_tutorial->dock();
    docks.camera = m_cameraDock;
    docks.lights = m_lightsDock;
    docks.viewportFilters = m_viewportFiltersDock;
    docks.uvLayout = m_uvLayoutDock;
    docks.tablet = m_tabletDock;
    m_layoutPresets = new LayoutPresets(this, docks);
    m_layoutPresets->setTutorialRunning([this] { return m_tutorial->active(); });
    m_windowsMenu->addSeparator();
    m_layoutPresets->addCommands(
        m_windowsMenu, [this](QMenu* menu, const QString& id, const QString& text, const QString& shortcut,
                              const QString& tip) { return addCommand(menu, id, text, shortcut, tip); });
    connect(m_layoutPresets, &LayoutPresets::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });
    // A panel behind another tab is off screen: its controls leave the Tab order.
    trackPanelFocus(this);
}

} // namespace cumadh::app
