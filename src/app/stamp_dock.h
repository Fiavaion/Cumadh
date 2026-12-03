#pragma once

// The Stamps panel (MUDBOX_PARITY §5 "Stamps (alpha applied per dab)": "Library panel of image
// alphas ...; user folders"; §3 "Use Stamp"), in the tool tray.
//
//   library       the stamp library as a grid of pictures with search, Favourites and Recent
//                 (library_view.h): "None (no stamp)" first, then the default stamps and the
//                 user's folder. Choosing one (a click, or Enter) gives the current brush that
//                 stamp and turns its stamp on; "None" turns it off. The grid follows the brush:
//                 the current brush's stamp carries the tick and is the current tile.
//   Add Images…   beside the search box: copies images into the user folder.
//
// The stamp's options are the Properties panel's Stamp section (properties/stamp_section.h), whose
// stamp button opens the same library as a popup (library_popup.h). Every control is a Tab stop
// with a name; keys without Ctrl or Alt stay with the focused control (widget_keys.h).

#include <QDockWidget>

class QPushButton;

namespace cumadh::app {

class AlphaShelf;
class LibraryStore;
class LibraryView;
class StrokeController;

class StampDock final : public QDockWidget {
    Q_OBJECT

  public:
    StampDock(StrokeController* strokes, AlphaShelf* stamps, QWidget* parent);

    LibraryView* library() const { return m_library; }
    // Gives the current brush the stamp `name` ("" for none), as choosing it in the grid does.
    void choose(const QString& name);

  private:
    void fillList();
    void sync();
    void addImages();

    StrokeController* m_strokes;
    AlphaShelf* m_stamps;
    LibraryStore* m_store = nullptr;
    LibraryView* m_library = nullptr;
    QPushButton* m_add = nullptr;
};

} // namespace cumadh::app
