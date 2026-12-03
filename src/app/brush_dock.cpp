#include "app/brush_dock.h"

#include "app/scroll_focus.h"
#include "app/stroke_controller.h"
#include "app/tray_layout.h"
#include "app/widget_keys.h"

#include <QAction>
#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace cumadh::app {
namespace {

// Size slider range in screen pixels (the spin box takes up to BrushPreset::kMaxSize).
constexpr int kSliderMaxSize = 500;
// The brush buttons: 18 brushes in rows of up to nine (two rows in the full-width tool tray
// under the viewport, layout_presets.h), above the scrolling settings so every brush stays in
// view in the short tray; in a narrow window, rows of three (tray_layout.h; QA 2026-10,
// half-screen windows).
constexpr int kMostButtonColumns = 9;
constexpr int kFewestButtonColumns = 3;

} // namespace

BrushDock::BrushDock(StrokeController* strokes,
                     const std::array<QAction*, sculpt::kBrushKindCount>& brushActions, QWidget* parent)
    : QDockWidget(tr("Sculpt Tools"), parent), m_strokes(strokes) {
    setObjectName(QStringLiteral("dock.sculptTools"));
    auto* panel = new QWidget(this);
    auto* brushes = new QWidget(panel);
    auto* contents = new QWidget(panel);

    // The brushes in §3's order, row by row (Tab follows the same order). They do not
    // scroll: only the settings below them do.
    auto* buttons = new TrayLayout(brushes, kFewestButtonColumns, kMostButtonColumns);
    for (std::size_t k = 0; k < brushActions.size(); ++k) {
        QAction* action = brushActions[k];
        auto* button = new QToolButton(brushes);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setFocusPolicy(Qt::StrongFocus); // a Tab stop, pressed with Space
        button->setAccessibleName(action->text().remove(QLatin1Char('&')));
        buttons->addWidget(button);
    }

    m_sizeSlider = new QSlider(Qt::Horizontal, contents);
    m_sizeSlider->setRange(1, kSliderMaxSize);
    m_sizeSlider->setAccessibleName(tr("Brush size in screen pixels"));
    m_sizeBox = new QSpinBox(contents);
    m_sizeBox->setRange(1, static_cast<int>(sculpt::BrushPreset::kMaxSize));
    m_sizeBox->setSuffix(tr(" px"));
    m_sizeBox->setAccessibleName(tr("Brush size in screen pixels"));
    m_strengthSlider = new QSlider(Qt::Horizontal, contents);
    m_strengthSlider->setRange(0, 100);
    m_strengthSlider->setAccessibleName(tr("Brush strength"));
    m_strengthBox = new QSpinBox(contents);
    m_strengthBox->setRange(0, 100);
    m_strengthBox->setAccessibleName(tr("Brush strength"));
    for (QSlider* slider : {m_sizeSlider, m_strengthSlider}) {
        slider->setFocusPolicy(Qt::StrongFocus);
    }

    auto* sizeRow = new QHBoxLayout;
    sizeRow->addWidget(m_sizeSlider, 1);
    sizeRow->addWidget(m_sizeBox);
    auto* strengthRow = new QHBoxLayout;
    strengthRow->addWidget(m_strengthSlider, 1);
    strengthRow->addWidget(m_strengthBox);
    auto* sizeLabel = new QLabel(tr("Si&ze:"), contents);
    sizeLabel->setBuddy(m_sizeSlider);
    auto* strengthLabel = new QLabel(tr("Stren&gth:"), contents);
    strengthLabel->setBuddy(m_strengthSlider);
    // MUDBOX_PARITY §3 "Stamp Spacing", "Steady Stroke (on/off, distance)"; PRD M2 stroke
    // smoothing. Created in Tab order, below Strength.
    m_spacingBox = new QSpinBox(contents);
    m_spacingBox->setRange(static_cast<int>(std::lround(sculpt::BrushPreset::kMinSpacing * 100.0f)),
                           static_cast<int>(std::lround(sculpt::BrushPreset::kMaxSpacing * 100.0f)));
    m_spacingBox->setSuffix(tr(" % of the radius"));
    m_spacingBox->setAccessibleName(tr("Dab spacing, percent of the brush radius"));
    m_steadyStroke = new QCheckBox(tr("Steady stro&ke"), contents);
    m_steadyStroke->setToolTip(tr("The brush trails the pointer on a string and moves only when the string "
                                  "is pulled taut, for smooth, deliberate strokes"));
    m_steadyDistance = new QSpinBox(contents);
    m_steadyDistance->setRange(0, static_cast<int>(sculpt::BrushPreset::kMaxSteadyStrokeDistance));
    m_steadyDistance->setSuffix(tr(" px"));
    m_steadyDistance->setAccessibleName(tr("Steady stroke string length in screen pixels"));
    m_smoothing = new QSpinBox(contents);
    m_smoothing->setRange(0, static_cast<int>(sculpt::BrushPreset::kMaxSmoothing));
    m_smoothing->setSuffix(tr(" px"));
    m_smoothing->setSpecialValueText(tr("Off"));
    m_smoothing->setAccessibleName(tr("Stroke smoothing in screen pixels"));
    auto* spacingLabel = new QLabel(tr("&Dab spacing:"), contents);
    spacingLabel->setBuddy(m_spacingBox);
    auto* distanceLabel = new QLabel(tr("String lengt&h:"), contents);
    distanceLabel->setBuddy(m_steadyDistance);
    // No free Alt letter is left in it (every one names another control or menu); Tab
    // reaches it after String length.
    auto* smoothingLabel = new QLabel(tr("Stroke smoothing:"), contents);
    smoothingLabel->setBuddy(m_smoothing);

    auto* form = new QFormLayout;
    form->addRow(sizeLabel, sizeRow);
    form->addRow(strengthLabel, strengthRow);
    form->addRow(spacingLabel, m_spacingBox);
    form->addRow(m_steadyStroke);
    form->addRow(distanceLabel, m_steadyDistance);
    form->addRow(smoothingLabel, m_smoothing);

    m_layout = new QVBoxLayout(contents);
    m_layout->addLayout(form);
    m_layout->addStretch();
    // The settings in a scroll area, so the panel does not hold the main window taller
    // than a small screen (the docks' minimum heights add up).
    auto* scroll = new QScrollArea(panel);
    scroll->setWidget(contents);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus); // Tab goes to the controls inside
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->addWidget(brushes);
    panelLayout->addWidget(scroll, 1);
    setWidget(panel);
    keepFocusInView(scroll); // Alt+Z, Alt+G, Alt+Y ... may land below the fold

    const auto setSize = [this](int value) { m_strokes->setSize(static_cast<float>(value)); };
    const auto setStrength = [this](int value) { m_strokes->setStrength(static_cast<float>(value)); };
    connect(m_sizeSlider, &QSlider::valueChanged, this, setSize);
    connect(m_sizeBox, &QSpinBox::valueChanged, this, setSize);
    connect(m_strengthSlider, &QSlider::valueChanged, this, setStrength);
    connect(m_strengthBox, &QSpinBox::valueChanged, this, setStrength);
    connect(m_spacingBox, &QSpinBox::valueChanged, this,
            [this](int percent) { m_strokes->setSpacing(static_cast<float>(percent) / 100.0f); });
    connect(m_steadyStroke, &QCheckBox::toggled, this, [this](bool on) { m_strokes->setSteadyStroke(on); });
    connect(m_steadyDistance, &QSpinBox::valueChanged, this,
            [this](int pixels) { m_strokes->setSteadyStrokeDistance(static_cast<float>(pixels)); });
    connect(m_smoothing, &QSpinBox::valueChanged, this,
            [this](int pixels) { m_strokes->setSmoothing(static_cast<float>(pixels)); });
    connect(m_strokes, &StrokeController::settingsChanged, this, &BrushDock::sync);
    sync();
    keepKeysForWidgets(brushes);
    keepKeysForWidgets(contents);
}

void BrushDock::addSection(QWidget* section) {
    m_layout->insertWidget(m_layout->count() - 1, section); // above the stretch
    keepKeysForWidgets(section);
}

void BrushDock::sync() {
    const sculpt::BrushPreset& preset = m_strokes->activePreset();
    const int size = static_cast<int>(preset.size);
    const int strength = static_cast<int>(preset.strength);
    const QSignalBlocker a(m_sizeSlider);
    const QSignalBlocker b(m_sizeBox);
    const QSignalBlocker c(m_strengthSlider);
    const QSignalBlocker d(m_strengthBox);
    const QSignalBlocker e(m_spacingBox);
    const QSignalBlocker f(m_steadyStroke);
    const QSignalBlocker g(m_steadyDistance);
    const QSignalBlocker h(m_smoothing);
    m_sizeSlider->setValue(std::min(size, kSliderMaxSize));
    m_sizeBox->setValue(size);
    m_strengthSlider->setValue(strength);
    m_strengthBox->setValue(strength);
    m_spacingBox->setValue(static_cast<int>(std::lround(preset.spacing * 100.0f)));
    m_steadyStroke->setChecked(preset.steadyStroke);
    m_steadyDistance->setValue(static_cast<int>(std::lround(preset.steadyStrokeDistance)));
    m_steadyDistance->setEnabled(preset.steadyStroke); // the length matters only when it is on
    m_smoothing->setValue(static_cast<int>(std::lround(preset.smoothing)));
}

} // namespace cumadh::app
