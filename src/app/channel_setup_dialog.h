#pragma once

// Set Up Channel (MUDBOX_PARITY §9 "texture size on layer creation (512-8192); UDIM
// tiles"; PRD M4 "UV-based painting at 4 k / 8 k; UDIM aware"; ADR-019 formats): the size
// of the channel's textures (1 k to 8 k, 4 k by default), their format (the channel's
// default, ADR-019, first; any other the channel can hold), and the UDIM tiles the
// object's UVs use, which each get a texture of that size. The memory an 8-bit RGBA
// 8 k tile takes fully painted is said, so 8 k on a lab machine is a choice made knowing it.

#include "paint/channel.h"
#include "paint/texture_format.h"

#include <QDialog>

#include <vector>

class QComboBox;
class QLabel;

namespace cumadh::app {

class ChannelSetupDialog final : public QDialog {
    Q_OBJECT

  public:
    ChannelSetupDialog(paint::PaintChannel channel, const QString& objectName, const std::vector<int>& udims,
                       QWidget* parent);

    int side() const;
    paint::TextureFormat format() const;

  private:
    void updateMemory();

    QComboBox* m_size = nullptr;
    QComboBox* m_format = nullptr;
    QLabel* m_memory = nullptr;
    std::vector<paint::TextureFormat> m_formats;
    std::size_t m_tiles = 0;
};

} // namespace cumadh::app
