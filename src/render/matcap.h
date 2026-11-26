#pragma once

// The default matcap, generated procedurally (MUDBOX_PARITY §10: matcap shading).
//
// A matcap is a picture of a lit sphere. Cumadh draws its own instead of shipping an
// image, so no third-party artwork is involved (CLAUDE.md: never copy Autodesk or
// Maxon assets). The matcap library of later milestones loads images from files.

#include <cstdint>
#include <vector>

namespace cumadh::render {

struct MatcapImage {
    uint32_t size = 0;         // width = height
    std::vector<uint8_t> rgba; // size * size texels, 8-bit sRGB-encoded RGBA, top row first
};

// A soft, neutral clay: warm light grey, a key light from the upper left, a dim fill
// from the right, a faint rim and a broad highlight. Texels outside the sphere's disc
// repeat the nearest rim colour, so filtering at the edge never picks up black.
MatcapImage generateClayMatcap(uint32_t size);

} // namespace cumadh::render
