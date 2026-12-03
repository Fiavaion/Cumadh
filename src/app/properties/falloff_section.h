#pragma once

// The Properties panel's Falloff section (properties_dock.h; MUDBOX_PARITY §4 "Falloff curves":
// presets, a curve editor with up to 8 points, reset; §3 "Strength on Pressure, Size on Pressure"): the
// current brush's falloff and pressure mapping curves, edited in one CurveEditor (curve_editor.h).
//
//   Curve     which curve the editor shows: Falloff, Strength on Pressure, Size on
//             Pressure
//   editor    the curve; every edit goes to the current brush at once
//             (StrokeController), so the next stroke uses it: the live preview is the
//             brush itself, and for the falloff the footprint disc beside the graph
//   Preset    the 12 falloff shapes (falloffPresets()); for the falloff only. It shows
//             the preset the brush's falloff equals, or "Custom" when it equals none
//             (after an edit), so it never names a shape the brush does not have
//   Reset     the brush's default falloff, or the straight pressure mapping
//   Strength on pressure / Size on pressure   whether the brush uses those mappings
//
// Each brush keeps its own curves for the session; saving them with brush presets is M3
// (PRD). Every control is a Tab stop with a label.

#include <QString>
#include <QWidget>

#include <string_view>

class QCheckBox;
class QComboBox;
class QPushButton;

namespace cumadh::app {

class CurveEditor;
class StrokeController;

// A falloff preset's name in the interface language, from its id ("hard" -> "Hard Edge";
// falloffPresets() names are English ids). The quick popup's falloff list uses it too.
QString falloffPresetName(std::string_view id);

class FalloffSection final : public QWidget {
    Q_OBJECT

  public:
    enum class Curve { Falloff, StrengthOnPressure, SizeOnPressure };

    FalloffSection(StrokeController* strokes, QWidget* parent);

    CurveEditor* editor() const { return m_editor; }
    QComboBox* curveChooser() const { return m_curve; }
    QComboBox* presetChooser() const { return m_preset; }

  private:
    Curve shownCurve() const;
    void sync();
    void applyEdit();
    void applyPreset(int index);
    void reset();

    StrokeController* m_strokes;
    QComboBox* m_curve = nullptr;
    CurveEditor* m_editor = nullptr;
    QComboBox* m_preset = nullptr;
    QPushButton* m_reset = nullptr;
    QCheckBox* m_strengthOnPressure = nullptr;
    QCheckBox* m_sizeOnPressure = nullptr;
};

} // namespace cumadh::app
