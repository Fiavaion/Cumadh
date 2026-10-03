// The main window's stamps, stencils and brush presets (MUDBOX_PARITY §5, §8 Q and S;
// PRD M3 "stamp library panel", "stencil library panel", "Brush presets"), and the dock
// arrangement (main_window.h).

#include "app/alpha_shelf.h"
#include "app/brush_dock.h"
#include "app/brush_presets.h"
#include "app/camera_dock.h"
#include "app/dock_panels.h"
#include "app/falloff_dock.h"
#include "app/hotkeys.h"
#include "app/layers_dock.h"
#include "app/lights_dock.h"
#include "app/main_window.h"
#include "app/material_dock.h"
#include "app/objects_dock.h"
#include "app/paint_layers_dock.h"
#include "app/paint_tools_dock.h"
#include "app/preset_dock.h"
#include "app/stamp_dock.h"
#include "app/stencil_controller.h"
#include "app/stencil_dock.h"
#include "app/stroke_controller.h"
#include "app/tablet_dock.h"
#include "app/uv_layout_dock.h"

#include <QAction>
#include <QDir>
#include <QMenu>
#include <QStandardPaths>
#include <QStatusBar>

namespace cre::app {
namespace {

QString userFolder(const QString& name) {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)).filePath(name);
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
    m_stencilDock = new StencilDock(m_stencil, m_stencils, show, transform, this);
    m_presetDock = new PresetDock(m_brushPresets, m_strokes, this);
    connect(m_presetDock, &PresetDock::message, this, showMessage);
    for (QDockWidget* dock :
         {static_cast<QDockWidget*>(m_stampDock), static_cast<QDockWidget*>(m_stencilDock),
          static_cast<QDockWidget*>(m_presetDock)}) {
        addDockWidget(Qt::LeftDockWidgetArea, dock);
    }
}

void MainWindow::addPanelCommands(QMenu* viewMenu) {
    struct Panel {
        QDockWidget* dock;
        const char* id; // unchanged from the toggles these replace: saved hotkeys still apply
        QString text;
        QString tip;
        const char* shortcut;
    };
    const Panel panels[] = {
        // MUDBOX_PARITY §11: the objects in the scene, with their visibility.
        {m_objectsDock, "window.objectsPanel", tr("Object&s Panel"),
         tr("Show the list of objects and their visibility, and move the keyboard focus to it"), ""},
        {m_layersDock, "window.layersPanel", tr("La&yers Panel"),
         tr("Show the sculpt layers of the shown level, and move the keyboard focus to them"), ""},
        {m_brushDock, "window.sculptToolsPanel", tr("Sculpt Too&ls Panel"),
         tr("Show the brushes and their size and strength, and move the keyboard focus to them"), ""},
        // PRD M4, MUDBOX_PARITY §1 Paint Tools tray, §7 and §9: painting and paint layers.
        {m_paintToolsDock, "window.paintToolsPanel", tr("Paint Tools Panel"),
         tr("Show the paint brushes, colour and channel, and move the keyboard focus to them"), ""},
        {m_paintLayersDock, "window.paintLayersPanel", tr("Paint Layers Panel"),
         tr("Show the paint layers of the current channel, and move the keyboard focus to them"), ""},
        {m_falloffDock, "window.falloffPanel", tr("Falloff Pa&nel"),
         tr("Show the current brush's falloff and pressure curves, and move the keyboard focus to them"), ""},
        {m_stampDock, "window.stampsPanel", tr("Stamps Panel"),
         tr("Show the stamp library and options, and move the keyboard focus to them"), ""},
        {m_stencilDock, "window.stencilsPanel", tr("Stencils Panel"),
         tr("Show the stencil library and options, and move the keyboard focus to them"), ""},
        {m_presetDock, "window.brushPresetsPanel", tr("Brush Presets Panel"),
         tr("Show the brush presets, and move the keyboard focus to them"), ""},
        // PRD M4, MUDBOX_PARITY §9 and §10: the current object's material, the lights.
        {m_materialDock, "window.materialPanel", tr("&Material Panel"),
         tr("Show the current object's material channels, and move the keyboard focus to them"), ""},
        {m_lightsDock, "window.lightsPanel", tr("Lig&hts Panel"),
         tr("Show the lights, the environment and the exposure, and move the keyboard focus to them"), ""},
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
        QAction* action = addCommand(viewMenu, QString::fromLatin1(panel.id), panel.text,
                                     QString::fromLatin1(panel.shortcut), panel.tip);
        QDockWidget* dock = panel.dock;
        connect(action, &QAction::triggered, dock, [dock] { showPanel(dock); });
    }
    QAction* close = addCommand(viewMenu, QStringLiteral("window.closePanel"), tr("Clos&e Panel"), QString(),
                                tr("Close the panel that has the keyboard focus"));
    connect(close, &QAction::triggered, this, [this] { closeFocusedPanel(this); });
}

void MainWindow::arrangeDocks() {
    // Right: Objects, Camera and Layers share one place (Layers in front, the panel used
    // most while sculpting), above Sculpt Tools and Falloff. Five panels stacked left
    // Layers about one row at 1366 x 768.
    tabifyDockWidget(m_objectsDock, m_layersDock);
    tabifyDockWidget(m_objectsDock, m_cameraDock);
    tabifyDockWidget(m_objectsDock, m_paintLayersDock); // per channel, beside the sculpt layers
    m_layersDock->raise();
    // Paint Tools shares Sculpt Tools' place (the tool trays, §1); paint mode brings it
    // to the front (main_window_paint.cpp).
    tabifyDockWidget(m_brushDock, m_paintToolsDock);
    m_brushDock->raise();
    // Left: Stamps, Stencils, Brush Presets, Material and Lights share the column's full
    // height.
    tabifyDockWidget(m_stampDock, m_stencilDock);
    tabifyDockWidget(m_stampDock, m_presetDock);
    tabifyDockWidget(m_stampDock, m_materialDock);
    tabifyDockWidget(m_stampDock, m_lightsDock);
    tabifyDockWidget(m_stampDock, m_uvLayoutDock);
    m_stampDock->raise();
    // Material, Lights and UV Layout start closed: more tabs would widen the column (and
    // narrow the viewport) for every sculpting session. View > Material Panel / Lights
    // Panel / UV Layout Panel open them in their place in this tab group (and Auto UV
    // brings UV Layout forward when it has unwrapped).
    m_materialDock->hide();
    m_lightsDock->hide();
    m_uvLayoutDock->hide();
    // A panel behind another tab is off screen: its controls leave the Tab order.
    trackPanelFocus(this);
}

} // namespace cre::app
