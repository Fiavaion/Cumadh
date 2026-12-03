#pragma once

// The Properties panel's Brush section (properties_dock.h; MUDBOX_PARITY §1 Properties, §3
// common properties "Size, Strength ... Stamp Spacing", §9 "Colour picker, colour swatches,
// opacity, flow"): the active brush's own settings, in one form whose rows follow the mode.
//
//   sculpt mode   the brush preset button: the preset the current sculpt brush was last given
//                 (StrokeController::applyPreset keeps its name), "No preset" if it is no longer in
//                 the library; pressing it asks for the presets library (choosePresetRequested,
//                 a popup, library_popup.h); Size and Strength of the current sculpt brush (§8 B /
//                 M adjust them by dragging in the viewport too)
//   paint mode    Size and Strength of the current paint brush (its opacity, the Airbrush's
//                 flow), the colour with the swatch history (the last colours painted with; a
//                 swatch picks its colour again), the channel strokes paint and its set-up, and
//                 the brush's own options (Dry Brush depth, Clone offset)
//   both          Dab spacing, as a percentage of the brush radius (StrokeController edits the
//                 brush that will paint, sculpt or paint)
//
// Each brush keeps its own values; switching brush shows the new one's. Every control is a Tab
// stop with an accessible name; colours are named by their sRGB hex value as well as shown,
// never by colour alone.

#include <QWidget>

#include <array>

class QAction;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QSlider;
class QSpinBox;
class QToolButton;

namespace cumadh::app {

class BrushPresets;
class ColourButton;
class PaintController;
class StrokeController;

class BrushSection final : public QWidget {
    Q_OBJECT

  public:
    // `setUpChannel`: the Paint menu's Set Up Channel command.
    BrushSection(StrokeController* strokes, PaintController* paint, BrushPresets* presets,
                 QAction* setUpChannel, QWidget* parent);

    QToolButton* presetButton() const { return m_preset; }
    ColourButton* colourButton() const { return m_colour; }
    QComboBox* channelBox() const { return m_channel; }

  signals:
    void choosePresetRequested();

  private:
    void showMode();
    void syncSculpt();
    void syncPreset();
    void syncPaint();
    void syncSwatches();
    void syncChannel();

    StrokeController* m_strokes;
    PaintController* m_paint;
    BrushPresets* m_presets;
    QFormLayout* m_form = nullptr;
    // Sculpt mode.
    QToolButton* m_preset = nullptr;
    QSlider* m_sizeSlider = nullptr;
    QSpinBox* m_sizeBox = nullptr;
    QSlider* m_strengthSlider = nullptr;
    QSpinBox* m_strengthBox = nullptr;
    // Both modes.
    QSpinBox* m_spacingBox = nullptr; // percent of the dab radius
    // Paint mode.
    QSlider* m_paintSizeSlider = nullptr;
    QSpinBox* m_paintSizeBox = nullptr;
    QSlider* m_paintStrengthSlider = nullptr;
    QSpinBox* m_paintStrengthBox = nullptr;
    ColourButton* m_colour = nullptr;
    std::array<QToolButton*, 8> m_swatches{};
    QComboBox* m_channel = nullptr;
    QLabel* m_channelState = nullptr;
    QDoubleSpinBox* m_dryDepth = nullptr;
    QDoubleSpinBox* m_cloneU = nullptr;
    QDoubleSpinBox* m_cloneV = nullptr;
    // A label (or a whole-row widget) of each row shown in sculpt mode only, and in paint mode only.
    std::array<QWidget*, 3> m_sculptRows{};
    std::array<QWidget*, 9> m_paintRows{};
};

} // namespace cumadh::app
