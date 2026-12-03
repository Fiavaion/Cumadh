#pragma once

// The quick popup (docs/design/ui-overhaul.md option A and recommendation 4, problem P9; owner
// decision 2026-12-03: Shift+Space, remappable): the active brush's essentials at the cursor, so
// they can be changed without leaving the model. Sculpt > Quick Brush Settings opens it
// (MainWindow, main_window_quick.cpp); like §8 B / M it acts on the brush the next stroke uses,
// the sculpt brush or, in paint mode, the paint brush.
//
//   heading    whose settings these are ("Sculpt brush: Wax", "Paint brush: Airbrush")
//   Size       slider and spin box, screen pixels (MUDBOX_PARITY §3 "Size")
//   Strength   slider and spin box, 0 to 100 (§3 "Strength"; a paint brush's opacity or flow)
//   Falloff    the 12 falloff shapes, or "Custom" (§4 presets), and Edit Curve…, which shows
//              the Properties panel's Falloff section for the curve editor
//   Stamp      the brush's stamp as a thumbnail button that opens the stamp library popup
//              (library_popup.h) on top of this one (§5)
//
// Every value goes to StrokeController, the model the Properties panel's Brush, Falloff and Stamp
// sections show too, so both stay in step whichever is used. It opens at the mouse pointer when
// that is over the viewport, else centred on the viewport, kept on the screen; the keyboard focus
// starts on the Size box and Tab cycles through the popup. Esc, the command's own key again, or a
// click outside closes it, and the focus goes back to where it was (returnFocusTo).

#include <QFrame>
#include <QPointer>

class QAction;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QToolButton;

namespace cumadh::app {

class AlphaShelf;
class PaintController;
class StrokeController;

class QuickPopup final : public QFrame {
    Q_OBJECT

  public:
    // `toggle`: the command that opens it, whose key closes it again. `returnFocusTo`: the widget
    // that gets the keyboard focus back when it closes. A popup window of `parent`, deleted on close.
    QuickPopup(StrokeController* strokes, PaintController* paint, AlphaShelf* stamps, QAction* toggle,
               QWidget* returnFocusTo, QWidget* parent);

    // Shows it with its top left corner at `globalPoint`, or centred on it, inside the available
    // area of the screen there, and focuses the Size box.
    void openAt(const QPoint& globalPoint, bool centred);

    QSlider* sizeSlider() const { return m_sizeSlider; }
    QSpinBox* sizeBox() const { return m_sizeBox; }
    QSlider* strengthSlider() const { return m_strengthSlider; }
    QSpinBox* strengthBox() const { return m_strengthBox; }
    QComboBox* falloffBox() const { return m_falloff; }
    QPushButton* editFalloffButton() const { return m_editFalloff; }
    QToolButton* stampButton() const { return m_stamp; }

  signals:
    void chooseStampRequested();
    void editFalloffRequested();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    void sync();
    // True for Esc and for the toggle command's key, which close the popup.
    bool closesPopup(const QKeyEvent* event) const;

    StrokeController* m_strokes;
    PaintController* m_paint;
    AlphaShelf* m_stamps;
    QPointer<QAction> m_toggle;
    QPointer<QWidget> m_returnFocusTo;
    QLabel* m_heading = nullptr;
    QSlider* m_sizeSlider = nullptr;
    QSpinBox* m_sizeBox = nullptr;
    QSlider* m_strengthSlider = nullptr;
    QSpinBox* m_strengthBox = nullptr;
    QComboBox* m_falloff = nullptr;
    QPushButton* m_editFalloff = nullptr;
    QToolButton* m_stamp = nullptr;
    QLabel* m_hint = nullptr;
};

} // namespace cumadh::app
