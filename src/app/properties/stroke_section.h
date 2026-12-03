#pragma once

// The Properties panel's Stroke section (properties_dock.h; MUDBOX_PARITY §3 "Steady Stroke
// (on/off, distance)", PRD M2 stroke smoothing): Steady stroke on or off with its string length,
// and stroke smoothing, of the brush that will paint or sculpt (StrokeController's active preset).
// Each brush keeps its own values.

#include <QWidget>

class QCheckBox;
class QSpinBox;

namespace cumadh::app {

class StrokeController;

class StrokeSection final : public QWidget {
    Q_OBJECT

  public:
    StrokeSection(StrokeController* strokes, QWidget* parent);

  private:
    void sync();

    StrokeController* m_strokes;
    QCheckBox* m_steadyStroke = nullptr;
    QSpinBox* m_steadyDistance = nullptr; // screen pixels
    QSpinBox* m_smoothing = nullptr;      // screen pixels, 0: off
};

} // namespace cumadh::app
