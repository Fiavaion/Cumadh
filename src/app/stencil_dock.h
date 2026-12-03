#pragma once

// The Stencils panel (MUDBOX_PARITY §5 "Stencils (screen-projected)": "Library panel;
// one active stencil at a time").
//
//   list          "None" and the stencil library with thumbnails (alpha_list.h); the
//                 current row is the active stencil (stencil_controller.h), fitted to
//                 the viewport when chosen
//   Add Images…   copies images into the user's stencil folder
//
// The stencil's options (Show stencil, Opacity, Invert, Tile, its placement as numbers, Fit to
// View) are the Properties panel's Stencil section (properties/stencil_section.h). Every control
// is a Tab stop with a name; keys without Ctrl or Alt stay with the focused control
// (widget_keys.h).

#include <QDockWidget>

class QListWidget;
class QPushButton;

namespace cumadh::app {

class AlphaShelf;
class StencilController;

class StencilDock final : public QDockWidget {
    Q_OBJECT

  public:
    StencilDock(StencilController* stencil, AlphaShelf* stencils, QWidget* parent);

    QListWidget* list() const { return m_list; }

  private:
    void fillList();
    void sync();
    void addImages();

    StencilController* m_stencil;
    AlphaShelf* m_stencils;
    QListWidget* m_list = nullptr;
    QPushButton* m_add = nullptr;
};

} // namespace cumadh::app
