#include "app/channel_setup_dialog.h"

#include "app/paint_controller.h"
#include "app/widget_keys.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QVBoxLayout>

#include <string>

namespace cumadh::app {
namespace {

QString formatName(const paint::TextureFormat& format) {
    const QString samples =
        format.channels == 4 ? ChannelSetupDialog::tr("RGBA") : ChannelSetupDialog::tr("value");
    switch (format.type) {
    case PixelType::UInt8:
        return format.colorSpace == ColorSpace::Srgb
                   ? ChannelSetupDialog::tr("%1, 8-bit sRGB").arg(samples)
                   : ChannelSetupDialog::tr("%1, 8-bit linear").arg(samples);
    case PixelType::UInt16: return ChannelSetupDialog::tr("%1, 16-bit").arg(samples);
    case PixelType::Float32: return ChannelSetupDialog::tr("%1, 32-bit float").arg(samples);
    }
    return {};
}

} // namespace

ChannelSetupDialog::ChannelSetupDialog(paint::PaintChannel channel, const QString& objectName,
                                       const std::vector<int>& udims, QWidget* parent)
    : QDialog(parent), m_tiles(udims.size()) {
    //: %1 channel (Diffuse...)
    setWindowTitle(tr("Set Up %1 Channel").arg(paintChannelTitle(channel)));

    m_size = new QComboBox(this);
    m_size->setAccessibleName(tr("Texture size"));
    for (const int side : {1024, 2048, 4096, 8192}) {
        m_size->addItem(tr("%1 x %1").arg(side), side);
    }
    m_size->setCurrentIndex(m_size->findData(4096));
    m_format = new QComboBox(this);
    m_format->setAccessibleName(tr("Texture format"));
    // The channel's default (ADR-019) first, then the others a stack can hold.
    const paint::TextureFormat preferred = paint::defaultFormat(channel);
    m_formats.push_back(preferred);
    const int channels = preferred.channels;
    for (const paint::TextureFormat& candidate :
         {paint::TextureFormat{PixelType::UInt8, channels, ColorSpace::Srgb},
          paint::TextureFormat{PixelType::UInt8, channels, ColorSpace::Linear},
          paint::TextureFormat{PixelType::UInt16, channels, ColorSpace::Linear},
          paint::TextureFormat{PixelType::Float32, channels, ColorSpace::Linear}}) {
        std::string error;
        if (!(candidate == preferred) && paint::validFormat(candidate, error)) {
            m_formats.push_back(candidate);
        }
    }
    for (std::size_t i = 0; i < m_formats.size(); ++i) {
        m_format->addItem(i == 0 ? tr("%1 (default)").arg(formatName(m_formats[i]))
                                 : formatName(m_formats[i]));
    }
    QStringList tiles;
    for (const int udim : udims) {
        tiles << QString::number(udim);
    }
    auto* tileText = new QLabel(tiles.join(QStringLiteral(", ")), this);
    tileText->setWordWrap(true);
    tileText->setAccessibleName(tr("UDIM tiles"));
    makeKeyboardReadable(tileText);
    m_memory = new QLabel(this);
    m_memory->setWordWrap(true);
    m_memory->setAccessibleName(tr("Memory"));
    makeKeyboardReadable(m_memory);

    auto* form = new QFormLayout;
    auto* objectLabel = new QLabel(objectName, this);
    form->addRow(tr("Object:"), objectLabel);
    auto* sizeLabel = new QLabel(tr("&Size:"), this);
    sizeLabel->setBuddy(m_size);
    form->addRow(sizeLabel, m_size);
    auto* formatLabel = new QLabel(tr("&Format:"), this);
    formatLabel->setBuddy(m_format);
    form->addRow(formatLabel, m_format);
    form->addRow(tr("UDIM tiles (from the UVs):"), tileText);
    form->addRow(m_memory);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);
    connect(m_size, &QComboBox::currentIndexChanged, this, &ChannelSetupDialog::updateMemory);
    connect(m_format, &QComboBox::currentIndexChanged, this, &ChannelSetupDialog::updateMemory);
    updateMemory();
}

int ChannelSetupDialog::side() const { return m_size->currentData().toInt(); }

paint::TextureFormat ChannelSetupDialog::format() const {
    const int index = m_format->currentIndex();
    return m_formats[static_cast<std::size_t>(index < 0 ? 0 : index)];
}

void ChannelSetupDialog::updateMemory() {
    const paint::TextureFormat f = format();
    const double bytes =
        static_cast<double>(side()) * side() * f.channels * static_cast<double>(bytesPerSample(f.type));
    const double perLayer = bytes * static_cast<double>(m_tiles);
    //: %1 megabytes per fully painted layer, %n number of tiles
    m_memory->setText(
        tr("A fully painted layer takes %1 MB (%n tile(s)); the GPU holds the composite and its "
           "mips (about a third more).",
           nullptr, static_cast<int>(m_tiles))
            .arg(QLocale().toString(perLayer / 1048576.0, 'f', 0)));
}

} // namespace cumadh::app
