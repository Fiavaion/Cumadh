#pragma once

// The Stencils panel (MUDBOX_PARITY §5 "Stencils (screen-projected)": "Library panel; one active
// stencil at a time"), in the tool tray.
//
//   library       the stencil library as a grid of pictures with search, Favourites and Recent
//                 (library_view.h): "None (no stencil)" first, then the default stencils and the
//                 user's folder. Choosing one (a click, or Enter) makes it the active stencil
//                 (stencil_controller.h), fitted to the viewport; the active one carries the tick
//   Add Images…   beside the search box: copies images into the user's stencil folder
//
// The stencil's options (Show stencil, Opacity, Invert, Tile, its placement as numbers, Fit to
// View) are the Properties panel's Stencil section (properties/stencil_section.h), whose stencil
// button opens the same library as a popup (library_popup.h). Every control is a Tab stop with a
// name; keys without Ctrl or Alt stay with the focused control (widget_keys.h).

#include <QDockWidget>

class QPushButton;

namespace cumadh::app {

class AlphaShelf;
class LibraryStore;
class LibraryView;
class StencilController;

class StencilDock final : public QDockWidget {
    Q_OBJECT

  public:
    StencilDock(StencilController* stencil, AlphaShelf* stencils, QWidget* parent);

    LibraryView* library() const { return m_library; }
    // Makes `name` the active stencil ("" for none), as choosing it in the grid does.
    void choose(const QString& name);

  private:
    void fillList();
    void sync();
    void addImages();

    StencilController* m_stencil;
    AlphaShelf* m_stencils;
    LibraryStore* m_store = nullptr;
    LibraryView* m_library = nullptr;
    QPushButton* m_add = nullptr;
};

} // namespace cumadh::app
