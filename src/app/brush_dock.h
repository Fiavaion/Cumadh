#pragma once

// The Sculpt Tools panel (MUDBOX_PARITY §1 "tool trays", §3): a tile per brush (tool_tile.h). The current
// brush's settings are the Properties panel's (properties_dock.h). The brush tiles show the
// Sculpt menu's actions, so their hotkeys are the hotkey system's (remappable) and the menu and
// the panel stay in step. Every tile is a Tab stop with an accessible name; Space presses a
// focused tile (widget_keys.h).

#include "sculpt/ops/brush_op.h"

#include <QDockWidget>

#include <array>

class QAction;

namespace cumadh::app {

class TrayLayout;

class BrushDock final : public QDockWidget {
    Q_OBJECT

  public:
    // `brushActions`: the checkable Sculpt menu actions, one per BrushKind in order.
    BrushDock(const std::array<QAction*, sculpt::kBrushKindCount>& brushActions, QWidget* parent);

    // The tiles' grid (shared cell width with the other tool tray: MainWindow::createPaintPanels).
    TrayLayout* tiles() const { return m_tiles; }

  private:
    TrayLayout* m_tiles = nullptr;
};

} // namespace cumadh::app
