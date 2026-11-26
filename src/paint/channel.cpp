#include "paint/channel.h"

namespace cumadh::paint {
namespace {

struct ChannelInfo {
    PaintChannel channel;
    std::string_view id;
    std::string_view name;
    TextureFormat format;
};

constexpr TextureFormat kColour8{PixelType::UInt8, 4, ColorSpace::Srgb};
constexpr TextureFormat kValue8{PixelType::UInt8, 2, ColorSpace::Linear};

constexpr std::array<ChannelInfo, 9> kChannels{{
    {PaintChannel::Diffuse, "diffuse", "Diffuse", kColour8},
    {PaintChannel::Specular, "specular", "Specular", kColour8},
    {PaintChannel::Gloss, "gloss", "Gloss", kValue8},
    {PaintChannel::Bump, "bump", "Bump", {PixelType::Float32, 2, ColorSpace::Linear}},
    {PaintChannel::Normal, "normal", "Normal", {PixelType::UInt16, 4, ColorSpace::Linear}},
    {PaintChannel::Reflection, "reflection", "Reflection", kColour8},
    {PaintChannel::Emissive, "emissive", "Emissive", {PixelType::Float32, 4, ColorSpace::Linear}},
    {PaintChannel::Opacity, "opacity", "Opacity", kValue8},
    {PaintChannel::Incandescence, "incandescence", "Incandescence", kColour8},
}};

constexpr std::array<PaintChannel, 9> kChannelList{
    PaintChannel::Diffuse,  PaintChannel::Specular, PaintChannel::Gloss,
    PaintChannel::Bump,     PaintChannel::Normal,   PaintChannel::Reflection,
    PaintChannel::Emissive, PaintChannel::Opacity,  PaintChannel::Incandescence,
};

} // namespace

const std::array<PaintChannel, 9>& allPaintChannels() { return kChannelList; }

std::string_view paintChannelId(PaintChannel channel) {
    return kChannels[static_cast<std::size_t>(channel)].id;
}

std::string_view paintChannelName(PaintChannel channel) {
    return kChannels[static_cast<std::size_t>(channel)].name;
}

std::optional<PaintChannel> paintChannelFromId(std::string_view id) {
    for (const ChannelInfo& info : kChannels) {
        if (info.id == id) {
            return info.channel;
        }
    }
    return std::nullopt;
}

TextureFormat defaultFormat(PaintChannel channel) {
    return kChannels[static_cast<std::size_t>(channel)].format;
}

} // namespace cumadh::paint
