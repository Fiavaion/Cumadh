// The main window's materials and lights (PRD M4 "Mudbox-style material panel; PBR lit
// viewport mode; lights (3 point + IBL)"; MUDBOX_PARITY §9, §10; ADR-018): the Material and
// Lights panels (the shading commands are main_window_view_modes.cpp's). Their place among the docks is
// arrangeDocks' (main_window_alphas.cpp).

#include "app/hotkeys.h"
#include "app/lighting_controller.h"
#include "app/lights_dock.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/material_dock.h"

#include <QAction>
#include <QMenu>
#include <QStatusBar>

namespace cumadh::app {

void MainWindow::createMaterialPanels(QMenu* viewMenu) {
    m_lighting = new LightingController(m_viewport, this);
    m_materials = new MaterialController(m_viewport, m_objectsDock, this);
    const auto showMessage = [this](const QString& text) { statusBar()->showMessage(text, 10'000); };
    connect(m_lighting, &LightingController::message, this, showMessage);
    connect(m_materials, &MaterialController::message, this, showMessage);

    // §10 shading modes (Matcap, Lit, Flat), the matcap library and the viewport filters.
    createViewModeMenus(viewMenu);

    m_materialDock = new MaterialDock(m_materials, m_lighting, this);
    m_lightsDock = new LightsDock(m_lighting, m_litAction, this);
    addDockWidget(Qt::BottomDockWidgetArea, m_materialDock); // the tool tray (layout_presets.h)
    addDockWidget(Qt::RightDockWidgetArea, m_lightsDock);
}

} // namespace cumadh::app
