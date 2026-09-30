#include "app/brush_dock.h"

#include "app/stroke_controller.h"
#include "app/widget_keys.h"

#include <QAction>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace cre::app {
namespace {

// Size slider range in screen pixels (the spin box takes up to BrushPreset::kMaxSize).
constexpr int kSliderMaxSize = 500;
// The brush buttons' grid: 17 brushes in rows of this many.
constexpr std::size_t kButtonColumns = 4;

} // namespace

BrushDock::BrushDock(StrokeController* strokes,
                     const std::array<QAction*, sculpt::kBrushKindCount>& brushActions, QWidget* parent)
    : QDockWidget(tr("Sculpt Tools"), parent), m_strokes(strokes) {
    setObjectName(QStringLiteral("dock.sculptTools"));
    auto* contents = new QWidget(this);

    // The brushes in §3's order, row by row (Tab follows the same order).
    auto* buttons = new QGridLayout;
    for (std::size_t k = 0; k < brushActions.size(); ++k) {
        QAction* action = brushActions[k];
        auto* button = new QToolButton(contents);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setFocusPolicy(Qt::StrongFocus); // a Tab stop, pressed with Space
        button->setAccessibleName(action->text().remove(QLatin1Char('&')));
        buttons->addWidget(button, static_cast<int>(k / kButtonColumns),
                           static_cast<int>(k % kButtonColumns));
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
    auto* form = new QFormLayout;
    form->addRow(sizeLabel, sizeRow);
    form->addRow(strengthLabel, strengthRow);

    m_layout = new QVBoxLayout(contents);
    m_layout->addLayout(buttons);
    m_layout->addLayout(form);
    m_layout->addStretch();
    // In a scroll area, so the panel does not hold the main window taller than a small
    // screen (the docks' minimum heights add up; 17 brush buttons are five rows).
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(contents);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus); // Tab goes to the controls inside
    setWidget(scroll);

    const auto setSize = [this](int value) { m_strokes->setSize(static_cast<float>(value)); };
    const auto setStrength = [this](int value) { m_strokes->setStrength(static_cast<float>(value)); };
    connect(m_sizeSlider, &QSlider::valueChanged, this, setSize);
    connect(m_sizeBox, &QSpinBox::valueChanged, this, setSize);
    connect(m_strengthSlider, &QSlider::valueChanged, this, setStrength);
    connect(m_strengthBox, &QSpinBox::valueChanged, this, setStrength);
    connect(m_strokes, &StrokeController::settingsChanged, this, &BrushDock::sync);
    sync();
    keepKeysForWidgets(contents);
}

void BrushDock::addSection(QWidget* section) {
    m_layout->insertWidget(m_layout->count() - 1, section); // above the stretch
    keepKeysForWidgets(section);
}

void BrushDock::sync() {
    const sculpt::BrushPreset& preset = m_strokes->preset(m_strokes->brush());
    const int size = static_cast<int>(preset.size);
    const int strength = static_cast<int>(preset.strength);
    const QSignalBlocker a(m_sizeSlider);
    const QSignalBlocker b(m_sizeBox);
    const QSignalBlocker c(m_strengthSlider);
    const QSignalBlocker d(m_strengthBox);
    m_sizeSlider->setValue(std::min(size, kSliderMaxSize));
    m_sizeBox->setValue(size);
    m_strengthSlider->setValue(strength);
    m_strengthBox->setValue(strength);
}

} // namespace cre::app
