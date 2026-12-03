#pragma once

// The Stamps panel (MUDBOX_PARITY §5 "Stamps (alpha applied per dab)": "Library panel of
// image alphas ...; user folders"; §3 "Use Stamp").
//
//   list      "None" and the stamp library (alpha_shelf.h) with thumbnails: the default
//             stamps, then the user's folder. Choosing one gives the current brush that
//             stamp and turns its stamp on; "None" turns it off. The list follows the
//             brush: it shows the current brush's stamp.
//   Add Images…   copies images into the user folder.
//
// The stamp's options are the Properties panel's Stamp section (properties/stamp_section.h).
// Every control is a Tab stop with a name; keys without Ctrl or Alt stay with the focused
// control (widget_keys.h).

#include <QDockWidget>

class QListWidget;
class QPushButton;

namespace cumadh::app {

class AlphaShelf;
class StrokeController;

class StampDock final : public QDockWidget {
    Q_OBJECT

  public:
    StampDock(StrokeController* strokes, AlphaShelf* stamps, QWidget* parent);

    QListWidget* list() const { return m_list; }

  private:
    void fillList();
    void sync();
    void chooseRow(int row);
    void addImages();

    StrokeController* m_strokes;
    AlphaShelf* m_stamps;
    QListWidget* m_list = nullptr;
    QPushButton* m_add = nullptr;
};

} // namespace cumadh::app
