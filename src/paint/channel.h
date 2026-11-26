#pragma once

// Paint channels (MUDBOX_PARITY §9 "Channels: Diffuse, Specular, Gloss, Bump, Normal,
// Reflection, Emissive, Opacity (should), Incandescence (should)") and the texture
// format each gets by default (ADR-019):
//
//   Diffuse        RGBA  8-bit sRGB    colour, as albedo maps are painted and stored
//   Specular       RGBA  8-bit sRGB    colour (a tint)
//   Gloss          value 8-bit linear  a 0-1 factor, not a colour
//   Bump           value float linear  a height: may go below 0 and above 1, and 8 bits
//                                       band when lit
//   Normal         RGBA  16-bit linear a tangent-space direction encoded 0-1; 8 bits
//                                       facet visibly under a raking light
//   Reflection     RGBA  8-bit sRGB    colour
//   Emissive       RGBA  float linear  emitted radiance may exceed 1 (HDR)
//   Opacity        value 8-bit linear  a 0-1 factor
//   Incandescence  RGBA  8-bit sRGB    colour (Mudbox's glow tint)
//
// Every format has alpha last (the paint coverage, texture_format.h). A channel stack
// may be created with another valid format (§9 "texture size on layer creation"; the bit
// depth is the user's choice in the New Layer dialog of a later slice).
//
// The PBR material slice names material channels in core; this enum is paint's own and
// will map onto those names when the two meet (docs/STATUS.md open item).

#include "paint/texture_format.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace cumadh::paint {

enum class PaintChannel : uint8_t {
    Diffuse,
    Specular,
    Gloss,
    Bump,
    Normal,
    Reflection,
    Emissive,
    Opacity,
    Incandescence,
};

// Every channel, in the order above.
const std::array<PaintChannel, 9>& allPaintChannels();
// "diffuse", "specular", ...: stored in files and in .cumadh paths
// (objects/<id>/paint/<channel>/..., ARCHITECTURE §8).
std::string_view paintChannelId(PaintChannel channel);
std::optional<PaintChannel> paintChannelFromId(std::string_view id);
// "Diffuse", "Specular", ...: shown in the UI.
std::string_view paintChannelName(PaintChannel channel);

TextureFormat defaultFormat(PaintChannel channel);

} // namespace cumadh::paint
