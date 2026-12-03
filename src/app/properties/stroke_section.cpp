#include "app/properties/stroke_section.h"

#include "app/stroke_controller.h"
#include "sculpt/ops/brush_op.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSpinBox>

#include <cmath>

namespace cumadh::app {

StrokeSection::StrokeSection(StrokeController* strokes, QWidget* parent)
    : QWidget(parent), m_strokes(strokes) {
    setObjectName(QStringLiteral("properties.stroke"));
    m_steadyStroke = new QCheckBox(tr("Steady stro&ke"), this);
    m_steadyStroke->setToolTip(tr("The brush trails the pointer on a string and moves only when the string "
                                  "is pulled taut, for smooth, deliberate strokes"));
    m_steadyDistance = new QSpinBox(this);
    m_steadyDistance->setRange(0, static_cast<int>(sculpt::BrushPreset::kMaxSteadyStrokeDistance));
    m_steadyDistance->setSuffix(tr(" px"));
    m_steadyDistance->setAccessibleName(tr("Steady stroke string length in screen pixels"));
    m_smoothing = new QSpinBox(this);
    m_smoothing->setRange(0, static_cast<int>(sculpt::BrushPreset::kMaxSmoothing));
    m_smoothing->setSuffix(tr(" px"));
    m_smoothing->setSpecialValueText(tr("Off"));
    m_smoothing->setAccessibleName(tr("Stroke smoothing in screen pixels"));
    auto* distanceLabel = new QLabel(tr("String lengt&h:"), this);
    distanceLabel->setBuddy(m_steadyDistance);
    // No free Alt letter is left in it (every one names another control or menu); Tab
    // reaches it after String length.
    auto* smoothingLabel = new QLabel(tr("Stroke smoothing:"), this);
    smoothingLabel->setBuddy(m_smoothing);

    auto* form = new QFormLayout(this);
    form->setContentsMargins(0, 0, 0, 0);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows); // a field under its label in a narrow column
    form->addRow(m_steadyStroke);
    form->addRow(distanceLabel, m_steadyDistance);
    form->addRow(smoothingLabel, m_smoothing);

    connect(m_steadyStroke, &QCheckBox::toggled, this, [this](bool on) { m_strokes->setSteadyStroke(on); });
    connect(m_steadyDistance, &QSpinBox::valueChanged, this,
            [this](int pixels) { m_strokes->setSteadyStrokeDistance(static_cast<float>(pixels)); });
    connect(m_smoothing, &QSpinBox::valueChanged, this,
            [this](int pixels) { m_strokes->setSmoothing(static_cast<float>(pixels)); });
    connect(m_strokes, &StrokeController::settingsChanged, this, &StrokeSection::sync);
    sync();
}

void StrokeSection::sync() {
    const sculpt::BrushPreset& preset = m_strokes->activePreset();
    const QSignalBlocker a(m_steadyStroke);
    const QSignalBlocker b(m_steadyDistance);
    const QSignalBlocker c(m_smoothing);
    m_steadyStroke->setChecked(preset.steadyStroke);
    m_steadyDistance->setValue(static_cast<int>(std::lround(preset.steadyStrokeDistance)));
    m_steadyDistance->setEnabled(preset.steadyStroke); // the length matters only when it is on
    m_smoothing->setValue(static_cast<int>(std::lround(preset.smoothing)));
}

} // namespace cumadh::app
