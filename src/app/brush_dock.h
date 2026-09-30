#pragma once

// The Sculpt Tools panel (MUDBOX_PARITY §1 "tool trays", §3): a button per brush and the
// current brush's Size and Strength (§3 common properties; §8 B / M adjust them by
// dragging in the viewport too). The brush buttons show the Sculpt menu's actions,
// so their hotkeys are the hotkey system's (remappable) and the menu and the panel stay
// in step. Every control is a Tab stop with a keyboard-readable label; Space presses a
// focused button (widget_keys.h).

#include "sculpt/ops/brush_op.h"

#include <QDockWidget>

#include <array>

class QAction;
class QSlider;
class QSpinBox;
class QVBoxLayout;

namespace cre::app {

class StrokeController;

class BrushDock final : public QDockWidget {
    Q_OBJECT

  public:
    // `brushActions`: the checkable Sculpt menu actions, one per BrushKind in order.
    BrushDock(StrokeController* strokes, const std::array<QAction*, sculpt::kBrushKindCount>& brushActions,
              QWidget* parent);

    // Adds a section (the Mirror panel) below the brush settings, keeping the panel's
    // keys (widget_keys.h).
    void addSection(QWidget* section);

  private:
    void sync();

    StrokeController* m_strokes;
    QVBoxLayout* m_layout = nullptr;
    QSlider* m_sizeSlider = nullptr;
    QSpinBox* m_sizeBox = nullptr;
    QSlider* m_strengthSlider = nullptr;
    QSpinBox* m_strengthBox = nullptr;
};

} // namespace cre::app
