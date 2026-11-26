#pragma once

// The Stencils panel (MUDBOX_PARITY §5 "Stencils (screen-projected)": "Library panel;
// one active stencil at a time"; "Show/hide Q"; "Opacity slider; Invert; Tile").
//
//   list          "None" and the stencil library with thumbnails (alpha_list.h); the
//                 current row is the active stencil (stencil_controller.h), fitted to
//                 the viewport when chosen
//   Add Images…   copies images into the user's stencil folder
//   Show stencil  the "Show Stencil" command (§8 Q): a hidden stencil does not act
//   Opacity, Invert stencil, Tile stencil   the stencil's options
//   Position X, Position Y, Angle, Scale     the stencil's placement as numbers: the
//                 keyboard's way to move, turn and scale it (WCAG 2.5.7 Dragging
//                 Movements; PRD §5 "all commands reachable by keyboard"), kept in step
//                 with the S+drags (§8) both ways
//   Fit to View   puts the stencil back whole and centred
//   a line saying how to move, turn and scale it (§8 S and the mouse buttons), with
//   the key the hotkey table has now
//
// Every control is a Tab stop with a name; keys without Ctrl or Alt stay with the
// focused control (widget_keys.h); the panel scrolls and keeps focus in view.

#include <QDockWidget>

class QAction;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;

namespace cumadh::app {

class AlphaShelf;
class StencilController;

class StencilDock final : public QDockWidget {
    Q_OBJECT

  public:
    // `showAction`: the checkable Show Stencil command; `transformAction`: Transform
    // Stencil, whose key the hint names.
    StencilDock(StencilController* stencil, AlphaShelf* stencils, QAction* showAction,
                QAction* transformAction, QWidget* parent);

    QListWidget* list() const { return m_list; }
    // The placement's fields (stencil.h StencilPlacement): x and y in viewport pixels,
    // the angle in degrees clockwise, the scale in percent (screen pixels per image pixel).
    QDoubleSpinBox* xBox() const { return m_x; }
    QDoubleSpinBox* yBox() const { return m_y; }
    QDoubleSpinBox* angleBox() const { return m_angle; }
    QDoubleSpinBox* scaleBox() const { return m_scale; }

  private:
    void fillList();
    void sync();
    void updateHint();
    void addImages();

    StencilController* m_stencil;
    AlphaShelf* m_stencils;
    QAction* m_transformAction;
    QListWidget* m_list = nullptr;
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
    QPushButton* m_add = nullptr;
    QLabel* m_hint = nullptr;
};

} // namespace cumadh::app
