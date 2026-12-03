// The main window's Auto UV (PRD M5 "xatlas integration ... UV editor view (view-only in
// MVP)"; MUDBOX_PARITY §13: xatlas auto-UV supersedes Mudbox's Quick UV mapping dialog;
// ADR-025): the Mesh > UV menu (uv_controller.h) and the UV Layout panel
// (uv_layout_dock.h). Their place among the docks is arrangeDocks' (main_window_alphas.cpp).

#include "app/main_window.h"
#include "app/objects_dock.h"
#include "app/uv_controller.h"
#include "app/uv_layout_dock.h"

#include <QStatusBar>

namespace cumadh::app {

void MainWindow::createUvPanels() {
    m_uv = new UvController(m_viewport, m_levels, m_paint, m_symmetry, m_meshMenu, m_hotkeys, this, this);
    connect(m_uv, &UvController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });
    m_uvLayoutDock = new UvLayoutDock(m_viewport, m_levels, m_uv, this);
    addDockWidget(Qt::RightDockWidgetArea, m_uvLayoutDock); // the right column (layout_presets.h)
    connect(m_objectsDock, &ObjectsDock::currentObjectChanged, m_uvLayoutDock, &UvLayoutDock::refresh);
    // A finished unwrap brings the layout forward (without taking the keyboard focus).
    connect(m_uv, &UvController::unwrapped, this, [this] {
        m_uvLayoutDock->show();
        m_uvLayoutDock->raise();
    });
}

} // namespace cumadh::app
