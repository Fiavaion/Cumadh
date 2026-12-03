#pragma once

// The Properties panel's Stamp section (properties_dock.h; MUDBOX_PARITY §5 Stamps "Properties:
// Rotate (fixed / follow stroke / random), Scale, Spacing, Randomize rotation/scale/strength,
// Invert, Fade"; §3 "Use Stamp"): the current brush's stamp and its options.
//
//   stamp button  the brush's stamp, its thumbnail and name ("None" without one); pressing it
//                 asks for the stamp library (chooseRequested), which opens as a popup at the
//                 button (library_popup.h), where choosing one gives it to the brush
//   options       the stamp options; each change goes to the brush at once
//                 (StrokeController::setStamp), so the next stroke uses it
//
// Every control is a Tab stop with a name (labels without Alt letters: the window's letters are
// taken).

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QSpinBox;
class QToolButton;

namespace cumadh::app {

class AlphaShelf;
class StrokeController;

class StampSection final : public QWidget {
    Q_OBJECT

  public:
    StampSection(StrokeController* strokes, AlphaShelf* stamps, QWidget* parent);

    QToolButton* stampButton() const { return m_button; }

  signals:
    void chooseRequested();

  private:
    void sync();
    void applyOptions();

    StrokeController* m_strokes;
    AlphaShelf* m_stamps;
    QToolButton* m_button = nullptr;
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
};

// A tool button showing an alpha's thumbnail beside its name, for the Stamp and Stencil
// sections: `name` empty shows `noneText` and no picture. `what` names the library in the
// accessible name ("Stamp: Crater. Press to choose another").
void showAlphaOnButton(QToolButton* button, const AlphaShelf& shelf, const QString& name,
                       const QString& noneText, const QString& what);

} // namespace cumadh::app
