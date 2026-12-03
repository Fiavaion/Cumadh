#pragma once

// The Paint Tools panel (MUDBOX_PARITY §1 "tool trays: ... Paint Tools", §9 "Tools: Paint
// Brush, Projection, Airbrush, ..., Paint Erase, Clone, Dry Brush"; PRD M4): Paint Mode and a
// button per paint brush. The current paint brush's settings (Size, Strength, colour, swatches,
// channel, its own options) are the Properties panel's in paint mode (properties_dock.h).
// Projection paints the active stencil's image.
//
// The brush tiles and Paint Mode show the Paint menu's actions, so their hotkeys are the
// hotkey system's (remappable). Every tile is a Tab stop with an accessible name.

#include <QDockWidget>

#include <array>

class QAction;

namespace cumadh::app {

class TrayLayout;

class PaintToolsDock final : public QDockWidget {
    Q_OBJECT

  public:
    // `brushActions`: the Paint menu's checkable brush actions, in PaintBrushKind order;
    // `paintMode` its Paint Mode command.
    PaintToolsDock(const std::array<QAction*, 6>& brushActions, QAction* paintMode, QWidget* parent);

    // The tiles' grid (shared cell width with the other tool tray: MainWindow::createPaintPanels).
    TrayLayout* tiles() const { return m_tiles; }

  private:
    TrayLayout* m_tiles = nullptr;
};

} // namespace cumadh::app
