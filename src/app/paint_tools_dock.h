#pragma once

// The Paint Tools panel (MUDBOX_PARITY §1 "tool trays: ... Paint Tools", §9 "Tools: Paint
// Brush, Projection, Airbrush, ..., Paint Erase, Clone, Dry Brush"; "Colour picker,
// colour swatches, opacity, flow"; PRD M4): Paint Mode, a button per paint brush, the
// current paint brush's Size and Strength (its opacity, the Airbrush's flow), the colour
// with the swatch history (the last colours painted with; a swatch picks its colour
// again), the channel strokes paint and its set-up, and the brush's own options (Dry
// Brush depth, Clone offset). Projection paints the active stencil's image (Stencils
// panel). Falloff, spacing, steady stroke, pressure curves and stamps are the Falloff,
// Sculpt Tools and Stamps panels' while paint mode is on (StrokeController).
//
// The brush buttons and Paint Mode show the Paint menu's actions, so their hotkeys are
// the hotkey system's (remappable). Every control is a Tab stop with an accessible name;
// colours are named by their sRGB hex value as well as shown, never by colour alone.

#include <QDockWidget>

#include <array>

class QAction;
class QComboBox;
class QDoubleSpinBox;
class QHBoxLayout;
class QLabel;
class QSlider;
class QSpinBox;
class QToolButton;

namespace cumadh::app {

class ColourButton;
class PaintController;
class StrokeController;

class PaintToolsDock final : public QDockWidget {
    Q_OBJECT

  public:
    // `brushActions`: the Paint menu's checkable brush actions, in PaintBrushKind order;
    // `paintMode` and `setUpChannel` its Paint Mode and Set Up Channel commands.
    PaintToolsDock(PaintController* paint, StrokeController* strokes,
                   const std::array<QAction*, 6>& brushActions, QAction* paintMode, QAction* setUpChannel,
                   QWidget* parent);

    ColourButton* colourButton() const { return m_colour; }
    QComboBox* channelBox() const { return m_channel; }

  private:
    void sync();
    void syncSwatches();
    void syncChannel();

    PaintController* m_paint;
    QSlider* m_sizeSlider = nullptr;
    QSpinBox* m_sizeBox = nullptr;
    QSlider* m_strengthSlider = nullptr;
    QSpinBox* m_strengthBox = nullptr;
    ColourButton* m_colour = nullptr;
    std::array<QToolButton*, 8> m_swatches{};
    QComboBox* m_channel = nullptr;
    QLabel* m_channelState = nullptr;
    QDoubleSpinBox* m_dryDepth = nullptr;
    QDoubleSpinBox* m_cloneU = nullptr;
    QDoubleSpinBox* m_cloneV = nullptr;
};

} // namespace cumadh::app
