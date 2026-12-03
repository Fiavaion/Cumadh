#pragma once

// The matcap library, generated procedurally (MUDBOX_PARITY §10 "Shading: Matcap (with
// library)").
//
// A matcap is a picture of a lit sphere. Cumadh draws its own instead of shipping images,
// so no third-party artwork is involved (CLAUDE.md: never copy Autodesk or Maxon assets):
// every look is a handful of numbers fed to one small shading function (matcap.cpp).

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace cumadh::render {

struct MatcapImage {
    uint32_t size = 0;         // width = height
    std::vector<uint8_t> rgba; // size * size texels, 8-bit sRGB-encoded RGBA, top row first
};

// The library, in menu order. Clay is the default.
enum class MatcapStyle {
    Clay,      // a soft, neutral clay: warm light grey, key light upper left, dim fill right
    RedWax,    // saturated red, softly wrapped light and a glossy highlight
    Porcelain, // near-white with a tight, bright highlight
    Slate,     // dark blue-grey stone with a cool rim
    Cavity,    // high-contrast grey: hard light and no fill, so crevices read dark
};
inline constexpr std::array<MatcapStyle, 5> kMatcapStyles = {
    MatcapStyle::Clay, MatcapStyle::RedWax, MatcapStyle::Porcelain, MatcapStyle::Slate, MatcapStyle::Cavity};

// A stable identifier for settings files ("clay", "redWax", ...); never translated.
const char* matcapId(MatcapStyle style);
// The style whose matcapId() is `id`; Clay for an unknown one.
MatcapStyle matcapFromId(std::string_view id);

// The style's sphere, `size` texels square. Deterministic. Texels outside the sphere's
// disc repeat the nearest rim colour, so filtering at the edge never picks up black.
MatcapImage generateMatcap(MatcapStyle style, uint32_t size);

} // namespace cumadh::render
