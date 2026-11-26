#pragma once

// The Stamps panel (MUDBOX_PARITY §5 "Stamps (alpha applied per dab)": "Library panel of
// image alphas ...; user folders"; "Properties: Rotate (fixed / follow stroke /
// random), Scale, Spacing, Randomize rotation/scale/strength, Invert, Fade"; §3 "Use
// Stamp").
//
//   list      "None" and the stamp library (alpha_shelf.h) with thumbnails: the default
//             stamps, then the user's folder. Choosing one gives the current brush that
//             stamp and turns its stamp on; "None" turns it off. The list follows the
//             brush: it shows the current brush's stamp.
//   Add Images…   copies images into the user folder.
//   options   the current brush's stamp options; each change goes to the brush at once
//             (StrokeController::setStamp), so the next stroke uses it.
//
// Every control is a Tab stop with a name (labels without Alt letters: the window's
// letters are taken); keys without Ctrl or Alt stay with the focused control
// (widget_keys.h). The panel scrolls and keeps the focused control in view.

#include <QDockWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;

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
    void applyOptions();
    void addImages();

    StrokeController* m_strokes;
    AlphaShelf* m_stamps;
    QListWidget* m_list = nullptr;
    QLabel* m_heading = nullptr;
    QComboBox* m_rotation = nullptr;
    QSpinBox* m_angle = nullptr;
    QSpinBox* m_scale = nullptr;
    QSpinBox* m_randomRotation = nullptr;
    QSpinBox* m_randomScale = nullptr;
    QSpinBox* m_randomStrength = nullptr;
    QCheckBox* m_randomFlip = nullptr;
    QCheckBox* m_invert = nullptr;
    QSpinBox* m_fade = nullptr;
    QCheckBox* m_ownSpacing = nullptr;
    QSpinBox* m_spacing = nullptr;
    QPushButton* m_add = nullptr;
};

} // namespace cumadh::app
