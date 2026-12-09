#include "app/material_dock.h"

#include "app/colour_button.h"
#include "app/item_delegate.h"
#include "app/lighting_controller.h"
#include "app/material_controller.h"
#include "app/scroll_focus.h"
#include "app/widget_keys.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

QString channelName(MaterialChannel channel) {
    switch (channel) {
    case MaterialChannel::Diffuse: return MaterialDock::tr("Diffuse");
    case MaterialChannel::Specular: return MaterialDock::tr("Specular");
    case MaterialChannel::Gloss: return MaterialDock::tr("Gloss");
    case MaterialChannel::Bump: return MaterialDock::tr("Bump");
    case MaterialChannel::Normal: return MaterialDock::tr("Normal");
    case MaterialChannel::Reflection: return MaterialDock::tr("Reflection");
    case MaterialChannel::Emissive: return MaterialDock::tr("Emissive");
    }
    return {};
}

QString channelTip(MaterialChannel channel) {
    switch (channel) {
    case MaterialChannel::Diffuse: return MaterialDock::tr("The surface's own colour");
    case MaterialChannel::Specular:
        return MaterialDock::tr("The colour and strength of the shine (0.04 for most non-metals)");
    case MaterialChannel::Gloss: return MaterialDock::tr("How sharp the shine is: 0 rough, 1 mirror-like");
    case MaterialChannel::Bump: return MaterialDock::tr("A height image whose slopes shade the surface");
    case MaterialChannel::Normal: return MaterialDock::tr("A tangent-space normal map");
    case MaterialChannel::Reflection: return MaterialDock::tr("How much the environment is reflected");
    case MaterialChannel::Emissive: return MaterialDock::tr("Light the surface gives off");
    }
    return {};
}

} // namespace

MaterialDock::MaterialDock(MaterialController* materials, LightingController* lighting, QWidget* parent)
    : QDockWidget(tr("Material"), parent), m_materials(materials), m_lighting(lighting) {
    setObjectName(QStringLiteral("dock.material"));
    auto* contents = new QWidget(this);

    m_object = new QLabel(contents);
    m_object->setWordWrap(true);
    makeKeyboardReadable(m_object);
    m_channels = new QListWidget(contents);
    m_channels->setObjectName(QStringLiteral("material.channels"));
    m_channels->setAccessibleName(tr("Material channels"));
    m_channels->setAccessibleDescription(tr("Check a channel to use it; the current one is edited below"));
    installItemDelegate(m_channels);
    for (std::size_t c = 0; c < kMaterialChannelCount; ++c) {
        auto* item = new QListWidgetItem(channelName(static_cast<MaterialChannel>(c)), m_channels);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        item->setToolTip(channelTip(static_cast<MaterialChannel>(c)));
    }
    m_channels->setCurrentRow(0);
    m_channels->setMinimumHeight(m_channels->sizeHintForRow(0) * static_cast<int>(kMaterialChannelCount) +
                                 2 * m_channels->frameWidth());

    m_colour = new ColourButton(tr("Channel colour"), contents);
    m_value = new QDoubleSpinBox(contents);
    m_value->setRange(0.0, 1.0);
    m_value->setDecimals(3);
    m_value->setSingleStep(0.05);
    m_value->setAccessibleName(tr("Channel value"));
    m_value->setKeyboardTracking(false);
    m_texture = new QLabel(contents);
    m_texture->setWordWrap(true);
    makeKeyboardReadable(m_texture);
    m_loadTexture = new QPushButton(tr("Load Texture…"), contents);
    m_loadTexture->setToolTip(tr("Use an image (or a UDIM tile set) for this channel"));
    m_clearTexture = new QPushButton(tr("Clear Texture"), contents);
    m_clearTexture->setToolTip(tr("Use the channel's value instead of its texture"));
    m_amount = new QDoubleSpinBox(contents);
    m_amount->setRange(-100.0, 100.0);
    m_amount->setDecimals(3);
    m_amount->setSingleStep(0.01);
    m_amount->setKeyboardTracking(false);
    m_amountLabel = new QLabel(contents);
    m_amountLabel->setBuddy(m_amount);
    m_flipGreen = new QCheckBox(tr("Flip green (Y down)"), contents);
    m_flipGreen->setToolTip(tr("For normal maps made for DirectX, whose green channel points down"));
    m_hint = new QLabel(contents);
    m_hint->setObjectName(QStringLiteral("material.hint"));
    m_hint->setWordWrap(true);
    makeKeyboardReadable(m_hint);
    auto* loadMaterial = new QPushButton(tr("Load Material…"), contents);
    auto* saveMaterial = new QPushButton(tr("Save Material…"), contents);
    auto* reload = new QPushButton(tr("Reload Textures"), contents);
    reload->setToolTip(tr("Read every texture file again, after editing them elsewhere"));

    auto* textureButtons = new QVBoxLayout; // stacked: the panel stays as narrow as its neighbours
    textureButtons->addWidget(m_loadTexture);
    textureButtons->addWidget(m_clearTexture);
    m_form = new QFormLayout;
    // Fields grow to the row's width, as in every Qt style but macOS's, which keeps them at their
    // size hint: the wrapped label beside them asks for no width (QSizePolicy::Ignored), so on
    // macOS it was 0 pixels wide and its text never showed.
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    // No mnemonics: Tab reaches every control (the letters are taken elsewhere in the window).
    auto* colourLabel = new QLabel(tr("Colour:"), contents);
    colourLabel->setBuddy(m_colour);
    auto* valueLabel = new QLabel(tr("Value:"), contents);
    valueLabel->setBuddy(m_value);
    m_form->addRow(colourLabel, m_colour);
    m_form->addRow(valueLabel, m_value);
    m_form->addRow(tr("Texture:"), m_texture);
    m_form->addRow(textureButtons);
    m_form->addRow(m_amountLabel, m_amount);
    m_form->addRow(m_flipGreen);
    auto* files = new QVBoxLayout; // stacked: the panel stays as narrow as its neighbours
    files->addWidget(loadMaterial);
    files->addWidget(saveMaterial);

    // Wrapped text asks for no width of its own: the panel stays as narrow as the panels it
    // shares the column with, and the viewport keeps its width.
    for (QLabel* label : {m_object, m_texture, m_hint}) {
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_object);
    layout->addWidget(m_channels);
    layout->addLayout(m_form);
    layout->addLayout(files);
    layout->addWidget(reload);
    layout->addWidget(m_hint);
    layout->addStretch(1);
    auto* scroll = new QScrollArea(this);
    scroll->setWidget(contents);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFocusPolicy(Qt::NoFocus);
    setWidget(scroll);
    keepFocusInView(scroll);

    connect(m_channels, &QListWidget::currentRowChanged, this, &MaterialDock::sync);
    connect(m_channels, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        const auto channel = channelAt(m_channels->row(item));
        const bool on = item->checkState() == Qt::Checked;
        edit([channel, on](Material& m) { m.channel(channel).enabled = on; });
    });
    connect(m_colour, &ColourButton::colourPicked, this, [this](Vec3 colour) {
        edit([this, colour](Material& m) { m.channel(currentChannel()).value = colour; });
    });
    connect(m_value, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        const float v = static_cast<float>(value);
        edit([this, v](Material& m) { m.channel(currentChannel()).value = {v, v, v}; });
    });
    connect(m_amount, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        edit([this, value](Material& m) { m.channel(currentChannel()).amount = static_cast<float>(value); });
    });
    connect(m_flipGreen, &QCheckBox::toggled, this,
            [this](bool on) { edit([on](Material& m) { m.normalFlipGreen = on; }); });
    connect(m_loadTexture, &QPushButton::clicked, this, &MaterialDock::loadTexture);
    connect(m_clearTexture, &QPushButton::clicked, this,
            [this] { m_materials->clearChannelTexture(currentChannel()); });
    connect(loadMaterial, &QPushButton::clicked, this, &MaterialDock::loadMaterial);
    connect(saveMaterial, &QPushButton::clicked, this, &MaterialDock::saveMaterial);
    connect(reload, &QPushButton::clicked, m_materials, &MaterialController::reloadTextures);
    connect(m_materials, &MaterialController::changed, this, &MaterialDock::sync);
    connect(m_materials, &MaterialController::paintedChannelsChanged, this, &MaterialDock::sync);
    connect(m_lighting, &LightingController::changed, this, &MaterialDock::sync);
    sync();
    keepKeysForWidgets(contents);
}

MaterialChannel MaterialDock::currentChannel() const {
    return channelAt(std::max(0, m_channels->currentRow()));
}

void MaterialDock::edit(const std::function<void(Material&)>& change) {
    Material material = m_materials->material();
    change(material);
    m_materials->setMaterial(material);
}

void MaterialDock::sync() {
    const QSignalBlocker a(m_channels);
    const QSignalBlocker b(m_value);
    const QSignalBlocker c(m_amount);
    const QSignalBlocker d(m_flipGreen);
    const bool hasObject = m_materials->currentObject().has_value();
    const Material material = m_materials->material();
    m_object->setText(hasObject ? tr("Object: %1").arg(m_materials->currentObjectName())
                                : tr("Object: none (import a mesh)"));
    for (int row = 0; row < m_channels->count(); ++row) {
        m_channels->item(row)->setCheckState(material.channel(channelAt(row)).enabled ? Qt::Checked
                                                                                      : Qt::Unchecked);
    }
    const MaterialChannel channel = currentChannel();
    const MaterialChannelSlot& slot = material.channel(channel);
    const bool colour = isColourChannel(channel);
    const bool value = channel == MaterialChannel::Gloss || channel == MaterialChannel::Reflection;
    const bool amount = channel == MaterialChannel::Bump || channel == MaterialChannel::Normal ||
                        channel == MaterialChannel::Emissive;
    m_form->setRowVisible(m_colour, colour);
    m_form->setRowVisible(m_value, value);
    m_form->setRowVisible(m_amount, amount);
    m_form->setRowVisible(m_flipGreen, channel == MaterialChannel::Normal);
    m_colour->setColour(slot.value);
    m_colour->setAccessibleName(tr("%1 colour").arg(channelName(channel)));
    m_value->setValue(slot.value.x);
    m_value->setAccessibleName(tr("%1 value").arg(channelName(channel)));
    m_amountLabel->setText(channel == MaterialChannel::Bump     ? tr("Height:")
                           : channel == MaterialChannel::Normal ? tr("Strength:")
                                                                : tr("Intensity:"));
    m_amount->setAccessibleName(m_amountLabel->text().chopped(1));
    m_amount->setToolTip(
        channel == MaterialChannel::Bump     ? tr("The height, in scene units, of white in the bump image")
        : channel == MaterialChannel::Normal ? tr("How strongly the normal map tilts the surface")
                                             : tr("How bright the emitted light is"));
    m_amount->setValue(slot.amount);
    m_flipGreen->setChecked(material.normalFlipGreen);
    m_texture->setText(slot.texture.empty() ? tr("None (the value above)")
                                            : QFileInfo(QString::fromStdString(slot.texture)).fileName());
    m_texture->setToolTip(QString::fromStdString(slot.texture));
    m_clearTexture->setEnabled(hasObject && !slot.texture.empty());
    for (QWidget* w : std::initializer_list<QWidget*>{m_channels, m_colour, m_value, m_amount, m_flipGreen,
                                                      m_loadTexture}) {
        w->setEnabled(hasObject);
    }
    // The guide: "Painted channels replace the texture in the viewport."
    QString hint = m_lighting->shading() == render::ShadingMode::Lit
                       ? tr("Shown in the viewport's lit shading.")
                       : tr("Materials show in lit shading: View > Lit Shading.");
    if (hasObject && m_materials->channelPainted(channel)) {
        //: %1 the material channel ("Diffuse")
        hint = tr("%1 is painted: the viewport shows its paint layers (Paint Layers panel), not this "
                  "texture or value.")
                   .arg(channelName(channel)) +
               (m_lighting->shading() == render::ShadingMode::Lit
                    ? QString()
                    : QStringLiteral(" ") + tr("Materials show in lit shading: View > Lit Shading."));
    }
    m_hint->setText(hint);
}

void MaterialDock::loadTexture() {
    const MaterialChannel channel = currentChannel();
    const QString path =
        QFileDialog::getOpenFileName(this, tr("Load %1 Texture").arg(channelName(channel)), m_lastDirectory,
                                     tr("Images (*.exr *.tif *.tiff *.png *.jpg *.jpeg)"));
    if (path.isEmpty()) {
        return;
    }
    m_lastDirectory = QFileInfo(path).absolutePath();
    QString error;
    if (!m_materials->setChannelTexture(channel, path, &error)) {
        QMessageBox::warning(this, tr("Load Texture"), error);
    }
}

void MaterialDock::loadMaterial() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Load Material"), m_lastDirectory,
                                                      tr("Cumadh materials (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    m_lastDirectory = QFileInfo(path).absolutePath();
    QString error;
    if (!m_materials->loadMaterial(path, &error)) {
        QMessageBox::warning(this, tr("Load Material"), error);
    }
}

void MaterialDock::saveMaterial() {
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Material"), m_lastDirectory,
                                                      tr("Cumadh materials (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    m_lastDirectory = QFileInfo(path).absolutePath();
    QString error;
    if (!m_materials->saveMaterial(path, &error)) {
        QMessageBox::warning(this, tr("Save Material"), error);
    }
}

} // namespace cumadh::app
