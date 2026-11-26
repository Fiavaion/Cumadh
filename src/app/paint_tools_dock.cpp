#include "app/paint_tools_dock.h"

#include "app/colour_button.h"
#include "app/paint_controller.h"
#include "app/scroll_focus.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"
#include "paint/channel_stack.h"

#include <QAction>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace cumadh::app {
namespace {

constexpr int kSliderMaxSize = 500;
// Two, so the tray (its names are long: "Paint Brush", "Projection") does not hold the
// right column wider than a half-screen window allows (QA 2026-10; main_window_layout.cpp).
constexpr std::size_t kButtonColumns = 2;

} // namespace

PaintToolsDock::PaintToolsDock(PaintController* paint, StrokeController* strokes,
                               const std::array<QAction*, 6>& brushActions, QAction* paintMode,
                               QAction* setUpChannel, QWidget* parent)
    : QDockWidget(tr("Paint Tools"), parent), m_paint(paint) {
    setObjectName(QStringLiteral("dock.paintTools"));
    auto* panel = new QWidget(this);
    auto* brushes = new QWidget(panel);
    auto* contents = new QWidget(panel);

    // Paint Mode, then the brushes (§9's order of the six), always in view.
    auto* buttons = new QGridLayout(brushes);
    auto* mode = new QToolButton(brushes);
    mode->setDefaultAction(paintMode);
    mode->setToolButtonStyle(Qt::ToolButtonTextOnly);
    mode->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    mode->setFocusPolicy(Qt::StrongFocus);
    mode->setAccessibleName(paintMode->text().remove(QLatin1Char('&')));
    buttons->addWidget(mode, 0, 0, 1, static_cast<int>(kButtonColumns));
    for (std::size_t k = 0; k < brushActions.size(); ++k) {
        auto* button = new QToolButton(brushes);
        button->setDefaultAction(brushActions[k]);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setAccessibleName(brushActions[k]->text().remove(QLatin1Char('&')));
        buttons->addWidget(button, 1 + static_cast<int>(k / kButtonColumns),
                           static_cast<int>(k % kButtonColumns));
    }

    // Size and Strength of the current paint brush.
    m_sizeSlider = new QSlider(Qt::Horizontal, contents);
    m_sizeSlider->setRange(1, kSliderMaxSize);
    m_sizeSlider->setAccessibleName(tr("Paint brush size in screen pixels"));
    m_sizeBox = new QSpinBox(contents);
    m_sizeBox->setRange(1, static_cast<int>(sculpt::BrushPreset::kMaxSize));
    m_sizeBox->setSuffix(tr(" px"));
    m_sizeBox->setAccessibleName(tr("Paint brush size in screen pixels"));
    m_strengthSlider = new QSlider(Qt::Horizontal, contents);
    m_strengthSlider->setRange(0, 100);
    m_strengthSlider->setAccessibleName(tr("Paint brush strength: opacity, or the Airbrush's flow"));
    m_strengthBox = new QSpinBox(contents);
    m_strengthBox->setRange(0, 100);
    m_strengthBox->setAccessibleName(tr("Paint brush strength: opacity, or the Airbrush's flow"));
    for (QSlider* slider : {m_sizeSlider, m_strengthSlider}) {
        slider->setFocusPolicy(Qt::StrongFocus);
    }
    auto* sizeRow = new QHBoxLayout;
    sizeRow->addWidget(m_sizeSlider, 1);
    sizeRow->addWidget(m_sizeBox);
    auto* strengthRow = new QHBoxLayout;
    strengthRow->addWidget(m_strengthSlider, 1);
    strengthRow->addWidget(m_strengthBox);
    auto* sizeLabel = new QLabel(tr("Size:"), contents);
    sizeLabel->setBuddy(m_sizeSlider);
    auto* strengthLabel = new QLabel(tr("Strength:"), contents);
    strengthLabel->setBuddy(m_strengthSlider);

    // §9 colour picker and swatches.
    m_colour = new ColourButton(tr("Paint colour"), contents);
    m_colour->setObjectName(QStringLiteral("paint.colour"));
    auto* colourLabel = new QLabel(tr("Colour:"), contents);
    colourLabel->setBuddy(m_colour);
    auto* swatchRow = new QHBoxLayout;
    for (std::size_t i = 0; i < m_swatches.size(); ++i) {
        auto* swatch = new QToolButton(contents);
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
    auto* swatchLabel = new QLabel(tr("Recent:"), contents);
    swatchLabel->setBuddy(m_swatches[0]);

    // The channel strokes paint (§9 channels), and its set-up.
    m_channel = new QComboBox(contents);
    m_channel->setObjectName(QStringLiteral("paint.channel"));
    m_channel->setAccessibleName(tr("Channel to paint"));
    for (const paint::PaintChannel channel : paint::allPaintChannels()) {
        m_channel->addItem(paintChannelTitle(channel), static_cast<int>(channel));
    }
    auto* channelLabel = new QLabel(tr("Channel:"), contents);
    channelLabel->setBuddy(m_channel);
    m_channelState = new QLabel(contents);
    m_channelState->setWordWrap(true);
    m_channelState->setAccessibleName(tr("Channel state"));
    makeKeyboardReadable(m_channelState);
    auto* setUp = new QPushButton(tr("Set Up Channel…"), contents);
    setUp->setObjectName(QStringLiteral("paint.setUpChannel"));
    setUp->setToolTip(setUpChannel->statusTip());
    connect(setUp, &QPushButton::clicked, setUpChannel, &QAction::trigger);

    // Brush options.
    m_dryDepth = new QDoubleSpinBox(contents);
    m_dryDepth->setRange(0.01, 1.0);
    m_dryDepth->setSingleStep(0.05);
    m_dryDepth->setDecimals(2);
    m_dryDepth->setAccessibleName(tr("Dry Brush depth, a fraction of the brush radius"));
    auto* dryLabel = new QLabel(tr("Dry Brush depth:"), contents);
    dryLabel->setBuddy(m_dryDepth);
    m_cloneU = new QDoubleSpinBox(contents);
    m_cloneV = new QDoubleSpinBox(contents);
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
    auto* cloneLabel = new QLabel(tr("Clone offset (U, V):"), contents);
    cloneLabel->setBuddy(m_cloneU);

    auto* form = new QFormLayout;
    form->addRow(sizeLabel, sizeRow);
    form->addRow(strengthLabel, strengthRow);
    form->addRow(colourLabel, m_colour);
    form->addRow(swatchLabel, swatchRow);
    form->addRow(channelLabel, m_channel);
    form->addRow(m_channelState);
    form->addRow(setUp);
    form->addRow(dryLabel, m_dryDepth);
    form->addRow(cloneLabel, cloneRow);
    auto* layout = new QVBoxLayout(contents);
    layout->addLayout(form);
    layout->addStretch();
    auto* scroll = new QScrollArea(panel);
    scroll->setWidget(contents);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus);
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->addWidget(brushes);
    panelLayout->addWidget(scroll, 1);
    setWidget(panel);
    keepFocusInView(scroll);

    const auto setSize = [this](int value) { m_paint->setSize(static_cast<float>(value)); };
    const auto setStrength = [this](int value) { m_paint->setStrength(static_cast<float>(value)); };
    connect(m_sizeSlider, &QSlider::valueChanged, this, setSize);
    connect(m_sizeBox, &QSpinBox::valueChanged, this, setSize);
    connect(m_strengthSlider, &QSlider::valueChanged, this, setStrength);
    connect(m_strengthBox, &QSpinBox::valueChanged, this, setStrength);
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
    connect(m_paint, &PaintController::settingsChanged, this, &PaintToolsDock::sync);
    connect(m_paint, &PaintController::brushChanged, this, &PaintToolsDock::sync);
    connect(strokes, &StrokeController::settingsChanged, this, &PaintToolsDock::sync); // B / M in paint mode
    connect(m_paint, &PaintController::colourChanged, this, &PaintToolsDock::sync);
    connect(m_paint, &PaintController::swatchesChanged, this, &PaintToolsDock::syncSwatches);
    connect(m_paint, &PaintController::layersChanged, this, &PaintToolsDock::syncChannel);
    sync();
    syncSwatches();
    syncChannel();
    keepKeysForWidgets(brushes);
    keepKeysForWidgets(contents);
}

void PaintToolsDock::sync() {
    const sculpt::BrushPreset& preset = m_paint->currentPreset();
    const QSignalBlocker a(m_sizeSlider);
    const QSignalBlocker b(m_sizeBox);
    const QSignalBlocker c(m_strengthSlider);
    const QSignalBlocker d(m_strengthBox);
    const QSignalBlocker e(m_dryDepth);
    const QSignalBlocker f(m_cloneU);
    const QSignalBlocker g(m_cloneV);
    m_sizeSlider->setValue(std::min(static_cast<int>(preset.size), kSliderMaxSize));
    m_sizeBox->setValue(static_cast<int>(preset.size));
    m_strengthSlider->setValue(static_cast<int>(preset.strength));
    m_strengthBox->setValue(static_cast<int>(preset.strength));
    m_colour->setColour(m_paint->colour());
    m_dryDepth->setValue(m_paint->dryDepth());
    m_cloneU->setValue(m_paint->cloneOffset().x);
    m_cloneV->setValue(m_paint->cloneOffset().y);
}

void PaintToolsDock::syncSwatches() {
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

void PaintToolsDock::syncChannel() {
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
