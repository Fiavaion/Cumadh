#pragma once

// One UDIM tile of one extracted map (MUDBOX_PARITY §6 "image size (512-8192, UDIM per
// tile)"; PRD M4 map extraction): its pixels as a core Image (core/image/image.h, 32-bit
// float, linear), which tile of UV space it covers, and what filled each texel. Writing
// the pixels to a file (EXR, TIFF, PNG) is the io layer's job (io/image, ADR-015): it
// takes `image` as it is, and names the tile's file by io/image/udim.h.
//
// Layout: Image's (top row first, `channels` interleaved samples per texel). Texel
// (x, y) of tile (uTile, vTile) covers the UV square [uTile + x / width,
// uTile + (x + 1) / width] x [vTile + 1 - (y + 1) / height, vTile + 1 - y / height]:
// row 0 is the top of the tile (v near vTile + 1), so the image looks the right way up
// in a viewer, and its centre is at u = uTile + (x + 0.5) / width,
// v = vTile + 1 - (y + 0.5) / height.
//
// UDIM numbering (the Mari convention every renderer reads): tile 1001 is UV [0,1]^2,
// u tiles 0..9 run along a row, v tiles stack above: udim = 1001 + uTile + 10 * vTile.

#include "core/image/image.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cre::bake {

inline constexpr uint32_t kFirstUdim = 1001;
inline constexpr uint32_t kUdimRowLength = 10;

// What filled a texel.
enum class Coverage : uint8_t {
    Empty = 0, // outside every UV triangle and beyond the padding
    Surface,   // a UV triangle covers it (conservatively: touches its square)
    Padding,   // filled from its neighbours by edge padding
};

struct UdimTile {
    uint32_t u = 0; // 0..9
    uint32_t v = 0; // 0..

    uint32_t udim() const { return kFirstUdim + u + kUdimRowLength * v; }
    friend bool operator==(const UdimTile&, const UdimTile&) = default;
};

// The tile of a UDIM number (1001 -> (0, 0), 1012 -> (1, 1)). `udim` must be >= 1001.
inline UdimTile tileOfUdim(uint32_t udim) {
    const uint32_t index = udim - kFirstUdim;
    return {index % kUdimRowLength, index / kUdimRowLength};
}

struct BakedTile {
    UdimTile tile;
    Image image;                    // Float32, linear, every sample 0 until baked
    std::vector<Coverage> coverage; // width * height, all Empty until baked

    // A tile of `width` x `height` texels of `channels` floats. Fails (with `error`)
    // where Image::create does: a size or channel count it refuses, or no memory.
    static std::optional<BakedTile> create(UdimTile tile, uint32_t width, uint32_t height, uint32_t channels,
                                           std::string& error);

    uint32_t width() const { return static_cast<uint32_t>(image.width()); }
    uint32_t height() const { return static_cast<uint32_t>(image.height()); }
    uint32_t channels() const { return static_cast<uint32_t>(image.channels()); }

    // Every sample, texel after texel (width * height * channels).
    std::vector<float>& pixels() { return *image.floatSamples(); }
    const std::vector<float>& pixels() const { return *image.floatSamples(); }

    std::size_t texelIndex(uint32_t x, uint32_t y) const { return std::size_t{y} * width() + x; }
    float* texel(uint32_t x, uint32_t y) { return pixels().data() + texelIndex(x, y) * channels(); }
    const float* texel(uint32_t x, uint32_t y) const {
        return pixels().data() + texelIndex(x, y) * channels();
    }
    Coverage coverageAt(uint32_t x, uint32_t y) const { return coverage[texelIndex(x, y)]; }
};

// Edge padding (MUDBOX_PARITY §6 "edge padding"): `texels` passes of dilation. Each
// pass fills every empty texel that has a filled neighbour (of the 8 around it, filled
// before the pass started) with the mean of those neighbours, and marks it Padding. So
// after n passes every texel within n texels (Chebyshev distance) of the surface is
// filled, and seams sample sensible colours when a renderer filters or mipmaps across
// an island's border. Deterministic: a pass reads only the state before it.
void padTile(BakedTile& tile, uint32_t texels);

} // namespace cre::bake
