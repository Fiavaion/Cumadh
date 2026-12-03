#pragma once

// The Properties panel's Stencil section (properties_dock.h; MUDBOX_PARITY §5 Stencils "one
// active stencil at a time"; "Show/hide Q"; "Opacity slider; Invert; Tile"):
//
//   stencil button  the active stencil, its thumbnail and name ("None" without one); pressing it
//                   asks for the stencil library (chooseRequested), a popup at the button
//                   (library_popup.h)
//   Show stencil    the "Show Stencil" command (§8 Q): a hidden stencil does not act
//   Opacity, Invert stencil, Tile stencil   the stencil's options
//   Position X, Position Y, Angle, Scale     the stencil's placement as numbers: the keyboard's
//                   way to move, turn and scale it (WCAG 2.5.7 Dragging Movements; PRD §5 "all
//                   commands reachable by keyboard"), kept in step with the S+drags (§8) both
//                   ways
//   Fit to View     puts the stencil back whole and centred
//   a line saying how to move, turn and scale it (§8 S and the mouse buttons), with the key the
//   hotkey table has now
//
// Every control is a Tab stop with a name.

#include <QWidget>

class QAction;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;

namespace cumadh::app {

class AlphaShelf;
class StencilController;

class StencilSection final : public QWidget {
    Q_OBJECT

  public:
    // `showAction`: the checkable Show Stencil command; `transformAction`: Transform Stencil,
    // whose key the hint names.
    StencilSection(StencilController* stencil, AlphaShelf* stencils, QAction* showAction,
                   QAction* transformAction, QWidget* parent);

    QToolButton* stencilButton() const { return m_button; }
    // The placement's fields (stencil.h StencilPlacement): x and y in viewport pixels, the angle
    // in degrees clockwise, the scale in percent (screen pixels per image pixel).
    QDoubleSpinBox* xBox() const { return m_x; }
    QDoubleSpinBox* yBox() const { return m_y; }
    QDoubleSpinBox* angleBox() const { return m_angle; }
    QDoubleSpinBox* scaleBox() const { return m_scale; }

  signals:
    void chooseRequested();

  private:
    void sync();
    void updateHint();

    StencilController* m_stencil;
    AlphaShelf* m_stencils;
    QAction* m_transformAction;
    QToolButton* m_button = nullptr;
    QCheckBox* m_show = nullptr;
    QSlider* m_opacitySlider = nullptr;
    QSpinBox* m_opacityBox = nullptr;
    QCheckBox* m_invert = nullptr;
    QCheckBox* m_tile = nullptr;
    QDoubleSpinBox* m_x = nullptr;
    QDoubleSpinBox* m_y = nullptr;
    QDoubleSpinBox* m_angle = nullptr;
    QDoubleSpinBox* m_scale = nullptr;
    QPushButton* m_fit = nullptr;
    QLabel* m_hint = nullptr;
};

} // namespace cumadh::app
