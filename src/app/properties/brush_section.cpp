#include "app/properties/brush_section.h"

#include "app/brush_presets.h"
#include "app/colour_button.h"
#include "app/paint_controller.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"
#include "paint/channel_stack.h"
#include "sculpt/ops/brush_op.h"

#include <QAction>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace cumadh::app {
namespace {

// Size slider range in screen pixels (the spin box takes up to BrushPreset::kMaxSize).
constexpr int kSliderMaxSize = 500;

QHBoxLayout* sliderRow(QSlider* slider, QSpinBox* box) {
    auto* row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(box);
    return row;
}

} // namespace

BrushSection::BrushSection(StrokeController* strokes, PaintController* paint, BrushPresets* presets,
                           QAction* setUpChannel, QWidget* parent)
    : QWidget(parent), m_strokes(strokes), m_paint(paint), m_presets(presets) {
    setObjectName(QStringLiteral("properties.brush"));

    // ---- Sculpt mode: the brush preset (PRD M3 brush presets), a popup of the presets library ----
    m_preset = new QToolButton(this);
    m_preset->setObjectName(QStringLiteral("properties.presetButton"));
    m_preset->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_preset->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_preset->setFocusPolicy(Qt::StrongFocus); // a Tab stop, pressed with Space
    auto* presetLabel = new QLabel(tr("Preset:"), this);
    presetLabel->setBuddy(m_preset);

    // ---- Sculpt mode: Size and Strength of the current sculpt brush (§3) ----
    m_sizeSlider = new QSlider(Qt::Horizontal, this);
    m_sizeSlider->setRange(1, kSliderMaxSize);
    m_sizeSlider->setAccessibleName(tr("Brush size in screen pixels"));
    m_sizeBox = new QSpinBox(this);
    m_sizeBox->setRange(1, static_cast<int>(sculpt::BrushPreset::kMaxSize));
    m_sizeBox->setSuffix(tr(" px"));
    m_sizeBox->setAccessibleName(tr("Brush size in screen pixels"));
    m_strengthSlider = new QSlider(Qt::Horizontal, this);
    m_strengthSlider->setRange(0, 100);
    m_strengthSlider->setAccessibleName(tr("Brush strength"));
    m_strengthBox = new QSpinBox(this);
    m_strengthBox->setRange(0, 100);
    m_strengthBox->setAccessibleName(tr("Brush strength"));
    auto* sizeLabel = new QLabel(tr("Si&ze:"), this);
    sizeLabel->setBuddy(m_sizeSlider);
    auto* strengthLabel = new QLabel(tr("Stren&gth:"), this);
    strengthLabel->setBuddy(m_strengthSlider);

    // ---- Paint mode: Size and Strength of the current paint brush (§9 opacity, flow) ----
    m_paintSizeSlider = new QSlider(Qt::Horizontal, this);
    m_paintSizeSlider->setRange(1, kSliderMaxSize);
    m_paintSizeSlider->setAccessibleName(tr("Paint brush size in screen pixels"));
    m_paintSizeBox = new QSpinBox(this);
    m_paintSizeBox->setRange(1, static_cast<int>(sculpt::BrushPreset::kMaxSize));
    m_paintSizeBox->setSuffix(tr(" px"));
    m_paintSizeBox->setAccessibleName(tr("Paint brush size in screen pixels"));
    m_paintStrengthSlider = new QSlider(Qt::Horizontal, this);
    m_paintStrengthSlider->setRange(0, 100);
    m_paintStrengthSlider->setAccessibleName(tr("Paint brush strength: opacity, or the Airbrush's flow"));
    m_paintStrengthBox = new QSpinBox(this);
    m_paintStrengthBox->setRange(0, 100);
    m_paintStrengthBox->setAccessibleName(tr("Paint brush strength: opacity, or the Airbrush's flow"));
    for (QSlider* slider : {m_sizeSlider, m_strengthSlider, m_paintSizeSlider, m_paintStrengthSlider}) {
        slider->setFocusPolicy(Qt::StrongFocus);
    }
    auto* paintSizeLabel = new QLabel(tr("Size:"), this);
    paintSizeLabel->setBuddy(m_paintSizeSlider);
    auto* paintStrengthLabel = new QLabel(tr("Strength:"), this);
    paintStrengthLabel->setBuddy(m_paintStrengthSlider);

    // ---- Both: MUDBOX_PARITY §3 "Stamp Spacing", below Strength in Tab order ----
    m_spacingBox = new QSpinBox(this);
    m_spacingBox->setRange(static_cast<int>(std::lround(sculpt::BrushPreset::kMinSpacing * 100.0f)),
                           static_cast<int>(std::lround(sculpt::BrushPreset::kMaxSpacing * 100.0f)));
    m_spacingBox->setSuffix(tr(" % of the radius"));
    m_spacingBox->setAccessibleName(tr("Dab spacing, percent of the brush radius"));
    auto* spacingLabel = new QLabel(tr("&Dab spacing:"), this);
    spacingLabel->setBuddy(m_spacingBox);

    // ---- Paint mode: §9 colour picker and swatches ----
    m_colour = new ColourButton(tr("Paint colour"), this);
    m_colour->setObjectName(QStringLiteral("paint.colour"));
    auto* colourLabel = new QLabel(tr("Colour:"), this);
    colourLabel->setBuddy(m_colour);
    auto* swatchRow = new QHBoxLayout;
    for (std::size_t i = 0; i < m_swatches.size(); ++i) {
        auto* swatch = new QToolButton(this);
        swatch->setObjectName(QStringLiteral("paint.swatch%1").arg(i));
        swatch->setFocusPolicy(Qt::StrongFocus);
        swatch->setAutoRaise(false);
        connect(swatch, &QToolButton::clicked, this, [this, i] {
            if (i < m_paint->swatches().size()) {
                m_paint->setColour(m_paint->swatches()[i]);
            }
        });
        m_swatches[i] = swatch;
        swatchRow->addWidget(swatch);
    }
    swatchRow->addStretch();
    auto* swatchLabel = new QLabel(tr("Recent:"), this);
    swatchLabel->setBuddy(m_swatches[0]);

    // The channel strokes paint (§9 channels), and its set-up.
    m_channel = new QComboBox(this);
    m_channel->setObjectName(QStringLiteral("paint.channel"));
    m_channel->setAccessibleName(tr("Channel to paint"));
    for (const paint::PaintChannel channel : paint::allPaintChannels()) {
        m_channel->addItem(paintChannelTitle(channel), static_cast<int>(channel));
    }
    auto* channelLabel = new QLabel(tr("Channel:"), this);
    channelLabel->setBuddy(m_channel);
    m_channelState = new QLabel(this);
    m_channelState->setWordWrap(true);
    m_channelState->setAccessibleName(tr("Channel state"));
    makeKeyboardReadable(m_channelState);
    auto* setUp = new QPushButton(tr("Set Up Channel…"), this);
    setUp->setObjectName(QStringLiteral("paint.setUpChannel"));
    setUp->setToolTip(setUpChannel->statusTip());
    connect(setUp, &QPushButton::clicked, setUpChannel, &QAction::trigger);

    // The paint brush's own options.
    m_dryDepth = new QDoubleSpinBox(this);
    m_dryDepth->setRange(0.01, 1.0);
    m_dryDepth->setSingleStep(0.05);
    m_dryDepth->setDecimals(2);
    m_dryDepth->setAccessibleName(tr("Dry Brush depth, a fraction of the brush radius"));
    auto* dryLabel = new QLabel(tr("Dry Brush depth:"), this);
    dryLabel->setBuddy(m_dryDepth);
    m_cloneU = new QDoubleSpinBox(this);
    m_cloneV = new QDoubleSpinBox(this);
    for (QDoubleSpinBox* box : {m_cloneU, m_cloneV}) {
        box->setRange(-10.0, 10.0);
        box->setSingleStep(0.01);
        box->setDecimals(3);
    }
    m_cloneU->setAccessibleName(tr("Clone offset in U"));
    m_cloneV->setAccessibleName(tr("Clone offset in V"));
    auto* cloneRow = new QHBoxLayout;
    cloneRow->addWidget(m_cloneU);
    cloneRow->addWidget(m_cloneV);
    auto* cloneLabel = new QLabel(tr("Clone offset (U, V):"), this);
    cloneLabel->setBuddy(m_cloneU);

    // One form, so the labels line up whatever the mode; showMode hides the other mode's rows.
    m_form = new QFormLayout(this);
    m_form->setContentsMargins(0, 0, 0, 0);
    m_form->setRowWrapPolicy(QFormLayout::WrapLongRows); // a field under its label in a narrow column
    m_form->addRow(presetLabel, m_preset);
    m_form->addRow(sizeLabel, sliderRow(m_sizeSlider, m_sizeBox));
    m_form->addRow(strengthLabel, sliderRow(m_strengthSlider, m_strengthBox));
    m_form->addRow(paintSizeLabel, sliderRow(m_paintSizeSlider, m_paintSizeBox));
    m_form->addRow(paintStrengthLabel, sliderRow(m_paintStrengthSlider, m_paintStrengthBox));
    m_form->addRow(spacingLabel, m_spacingBox);
    m_form->addRow(colourLabel, m_colour);
    m_form->addRow(swatchLabel, swatchRow);
    m_form->addRow(channelLabel, m_channel);
    m_form->addRow(m_channelState);
    m_form->addRow(setUp);
    m_form->addRow(dryLabel, m_dryDepth);
    m_form->addRow(cloneLabel, cloneRow);
    m_sculptRows = {presetLabel, sizeLabel, strengthLabel};
    m_paintRows = {paintSizeLabel, paintStrengthLabel, colourLabel, swatchLabel, channelLabel, m_channelState,
                   setUp,          dryLabel,           cloneLabel};

    const auto setSize = [this](int value) { m_strokes->setSize(static_cast<float>(value)); };
    const auto setStrength = [this](int value) { m_strokes->setStrength(static_cast<float>(value)); };
    connect(m_sizeSlider, &QSlider::valueChanged, this, setSize);
    connect(m_sizeBox, &QSpinBox::valueChanged, this, setSize);
    connect(m_strengthSlider, &QSlider::valueChanged, this, setStrength);
    connect(m_strengthBox, &QSpinBox::valueChanged, this, setStrength);
    connect(m_spacingBox, &QSpinBox::valueChanged, this,
            [this](int percent) { m_strokes->setSpacing(static_cast<float>(percent) / 100.0f); });
    const auto setPaintSize = [this](int value) { m_paint->setSize(static_cast<float>(value)); };
    const auto setPaintStrength = [this](int value) { m_paint->setStrength(static_cast<float>(value)); };
    connect(m_paintSizeSlider, &QSlider::valueChanged, this, setPaintSize);
    connect(m_paintSizeBox, &QSpinBox::valueChanged, this, setPaintSize);
    connect(m_paintStrengthSlider, &QSlider::valueChanged, this, setPaintStrength);
    connect(m_paintStrengthBox, &QSpinBox::valueChanged, this, setPaintStrength);
    connect(m_colour, &ColourButton::colourPicked, m_paint, &PaintController::setColour);
    connect(m_channel, &QComboBox::currentIndexChanged, this, [this] {
        m_paint->setChannel(static_cast<paint::PaintChannel>(m_channel->currentData().toInt()));
    });
    connect(m_dryDepth, &QDoubleSpinBox::valueChanged, this,
            [this](double depth) { m_paint->setDryDepth(static_cast<float>(depth)); });
    const auto setClone = [this] {
        m_paint->setCloneOffset(
            {static_cast<float>(m_cloneU->value()), static_cast<float>(m_cloneV->value())});
    };
    connect(m_cloneU, &QDoubleSpinBox::valueChanged, this, setClone);
    connect(m_cloneV, &QDoubleSpinBox::valueChanged, this, setClone);

    connect(m_preset, &QToolButton::clicked, this, &BrushSection::choosePresetRequested);
    connect(m_strokes, &StrokeController::settingsChanged, this, &BrushSection::syncSculpt);
    connect(m_strokes, &StrokeController::settingsChanged, this, &BrushSection::syncPreset);
    connect(m_presets, &BrushPresets::changed, this, &BrushSection::syncPreset);
    connect(m_strokes, &StrokeController::settingsChanged, this, &BrushSection::syncPaint); // B / M in paint
    connect(m_paint, &PaintController::settingsChanged, this, &BrushSection::syncPaint);
    connect(m_paint, &PaintController::brushChanged, this, &BrushSection::syncPaint);
    connect(m_paint, &PaintController::colourChanged, this, &BrushSection::syncPaint);
    connect(m_paint, &PaintController::swatchesChanged, this, &BrushSection::syncSwatches);
    connect(m_paint, &PaintController::layersChanged, this, &BrushSection::syncChannel);
    connect(m_paint, &PaintController::modeChanged, this, &BrushSection::showMode);
    syncSculpt();
    syncPreset();
    syncPaint();
    syncSwatches();
    syncChannel();
    showMode();
}

void BrushSection::showMode() {
    const bool painting = m_paint->paintMode();
    for (QWidget* row : m_sculptRows) {
        m_form->setRowVisible(row, !painting);
    }
    for (QWidget* row : m_paintRows) {
        m_form->setRowVisible(row, painting);
    }
}

void BrushSection::syncSculpt() {
    // The sculpt brush's own values, whatever the mode (activePreset is the paint brush's in
    // paint mode).
    const sculpt::BrushPreset& preset = m_strokes->preset(m_strokes->brush());
    const int size = static_cast<int>(preset.size);
    const int strength = static_cast<int>(preset.strength);
    const QSignalBlocker a(m_sizeSlider);
    const QSignalBlocker b(m_sizeBox);
    const QSignalBlocker c(m_strengthSlider);
    const QSignalBlocker d(m_strengthBox);
    const QSignalBlocker e(m_spacingBox);
    m_sizeSlider->setValue(std::min(size, kSliderMaxSize));
    m_sizeBox->setValue(size);
    m_strengthSlider->setValue(strength);
    m_strengthBox->setValue(strength);
    m_spacingBox->setValue(static_cast<int>(std::lround(m_strokes->activePreset().spacing * 100.0f)));
}

void BrushSection::syncPreset() {
    const QString name = QString::fromStdString(m_strokes->preset(m_strokes->brush()).name);
    const bool known = m_presets->find(name) != nullptr;
    const QString shown = known ? name : tr("No preset");
    m_preset->setText(shown);
    //: %1 the preset's name, or "No preset"
    m_preset->setAccessibleName(tr("Brush preset: %1").arg(shown));
    m_preset->setAccessibleDescription(tr("Press to choose another from the brush presets"));
    m_preset->setToolTip(known ? tr("The preset this brush was last given. Press to choose another")
                               : tr("Press to choose a brush preset"));
}

void BrushSection::syncPaint() {
    const sculpt::BrushPreset& preset = m_paint->currentPreset();
    const QSignalBlocker a(m_paintSizeSlider);
    const QSignalBlocker b(m_paintSizeBox);
    const QSignalBlocker c(m_paintStrengthSlider);
    const QSignalBlocker d(m_paintStrengthBox);
    const QSignalBlocker e(m_dryDepth);
    const QSignalBlocker f(m_cloneU);
    const QSignalBlocker g(m_cloneV);
    m_paintSizeSlider->setValue(std::min(static_cast<int>(preset.size), kSliderMaxSize));
    m_paintSizeBox->setValue(static_cast<int>(preset.size));
    m_paintStrengthSlider->setValue(static_cast<int>(preset.strength));
    m_paintStrengthBox->setValue(static_cast<int>(preset.strength));
    m_colour->setColour(m_paint->colour());
    m_dryDepth->setValue(m_paint->dryDepth());
    m_cloneU->setValue(m_paint->cloneOffset().x);
    m_cloneV->setValue(m_paint->cloneOffset().y);
}

void BrushSection::syncSwatches() {
    const std::vector<Vec3>& swatches = m_paint->swatches();
    const int side = fontMetrics().height();
    for (std::size_t i = 0; i < m_swatches.size(); ++i) {
        QToolButton* swatch = m_swatches[i];
        if (i < swatches.size()) {
            const QColor shown = displayColour(swatches[i]);
            QPixmap patch(side, side);
            patch.fill(shown);
            QPainter painter(&patch);
            painter.setPen(palette().color(QPalette::ButtonText));
            painter.drawRect(0, 0, side - 1, side - 1);
            swatch->setIcon(QIcon(patch));
            const QString hex = shown.name(QColor::HexRgb).toUpper();
            //: %1 the swatch's place (1 newest), %2 its colour as sRGB hex
            swatch->setAccessibleName(tr("Recent colour %1: %2").arg(i + 1).arg(hex));
            swatch->setToolTip(tr("Paint with %1 again").arg(hex));
            swatch->setEnabled(true);
        } else {
            swatch->setIcon(QIcon());
            swatch->setAccessibleName(tr("Recent colour %1: none yet").arg(i + 1));
            swatch->setToolTip(tr("Colours you paint with appear here"));
            swatch->setEnabled(false);
        }
    }
}

void BrushSection::syncChannel() {
    {
        const QSignalBlocker blocker(m_channel);
        m_channel->setCurrentIndex(m_channel->findData(static_cast<int>(m_paint->channel())));
    }
    const paint::ChannelStack* stack = m_paint->stack();
    const QString object = m_paint->objectName();
    if (object.isEmpty()) {
        m_channelState->setText(tr("No object."));
    } else if (stack == nullptr) {
        //: %1 channel, %2 object
        m_channelState->setText(
            tr("%1 is not set up on %2 yet.").arg(paintChannelTitle(m_paint->channel()), object));
    } else {
        //: %1 object, %2 size in texels, %n number of layers
        m_channelState->setText(
            tr("%1: %2 x %2 texels, %n layer(s).", nullptr, static_cast<int>(stack->layers().size()))
                .arg(object)
                .arg(stack->side()));
    }
}

} // namespace cumadh::app
