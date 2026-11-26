#pragma once

// A material texture's texels as the GPU takes them, with their mip chain (ARCHITECTURE
// ADR-018). Vulkan-free, so it is unit-tested.
//
// Every texture becomes four channels (the formats every Vulkan device samples and
// filters: RGBA8 and RGBA16F):
//   - 8-bit images stay 8-bit: R8G8B8A8_SRGB when the channel is a colour channel and the
//     image is tagged sRGB (the GPU decodes on sampling), else R8G8B8A8_UNORM;
//   - 16-bit and float images become half floats (R16G16B16A16_SFLOAT), sRGB-tagged ones
//     decoded to linear first for colour channels.
// Grey images spread to RGB; a missing alpha is 1. Mip levels are 2 x 2 box filters (odd
// sizes repeat their last row or column), averaged in linear light for sRGB data, down to
// 1 x 1.

#include "core/image/image.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

namespace cumadh {
class Image;
}

namespace cumadh::render {

enum class TexelFormat { Rgba8Srgb, Rgba8Unorm, Rgba16Float };

uint32_t texelBytes(TexelFormat format);

struct TextureData {
    int width = 0;
    int height = 0;
    TexelFormat format = TexelFormat::Rgba8Unorm;
    std::vector<std::vector<std::byte>> levels; // level 0 first
};

// `decodeSrgb`: the channel holds colour, so an sRGB tag means what it says; data channels
// pass false and read the values as they are.
TextureData textureFromImage(const Image& image, bool decodeSrgb);

int mipLevelCount(int width, int height);

// The sRGB byte of a linear value as the mip levels encode it: round(encode(clamp(x)) x
// 255) with the IEC 61966-2-1 curve in float (referenceSrgbByte, the formula itself),
// evaluated through a table of its 255 thresholds (linearToSrgbByte, no pow per texel).
uint8_t referenceSrgbByte(float linear);
uint8_t linearToSrgbByte(float linear);
// The tables behind them, for the GPU painter's port (ADR-023): the linear value of each 8-bit
// sRGB code as the levels decode it, and the 255 thresholds linearToSrgbByte counts.
const std::array<float, 256>& displaySrgbDecodeTable();
const std::array<float, 255>& displaySrgbThresholds();

// The format textureFromImage gives an image of this sample type and colour space.
TexelFormat texelFormatFor(PixelType type, ColorSpace colorSpace, bool decodeSrgb);

// ---- Partial updates (ADR-019 paint channels, the M4 paint slice) ----------------------
//
// A square texture whose side is a power of two of at least kTextureBlock texels, cut
// into kTextureBlock x kTextureBlock blocks (a paint channel's 64 x 64 composite tiles),
// can be updated block by block with exactly the bytes textureFromImage gives the whole
// image, every mip level included: with power-of-two sizes every 2 x 2 box of a level
// lies in one block up to the block's own 1 x 1 level (level 6), and the levels above
// are 2 x 2 boxes of those 1 x 1 values. So a changed block rewrites its own 64 x 64,
// 32 x 32, ..., 1 x 1 texels (blockLevels) and one texel of every level above it
// (BlockPyramid), each computed from the same float values in the same order as
// textureFromImage computes them. A texture that starts all zero (a transparent paint
// channel) and receives every changed block's regions holds the bytes of a full upload
// (tests/render/texture_data_test.cpp).

inline constexpr int kTextureBlock = 64;

// A rectangle of one mip level's texels, tightly packed in the texture's format.
struct TextureRegion {
    int level = 0;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    std::vector<std::byte> bytes;
};

// Levels 0 .. 6 of block (blockX, blockY), whose texels are `block` (kTextureBlock
// square, of the whole texture's sample type and colour space), appended to `out`; `top`
// gets the block's 1 x 1 level in linear floats (RGBA), for BlockPyramid. Thread-safe:
// blocks may be converted in parallel.
void blockLevels(const Image& block, int blockX, int blockY, bool decodeSrgb, std::vector<TextureRegion>& out,
                 std::array<float, 4>& top);

// The mip levels above the blocks (7 and up) of a texture of `side` x `side` texels.
class BlockPyramid {
  public:
    BlockPyramid(int side, TexelFormat format); // all zero
    int side() const { return m_side; }
    TexelFormat format() const { return m_format; }
    // Block (bx, by)'s 1 x 1 level is now `top` (blockLevels).
    void setTop(int bx, int by, const std::array<float, 4>& top);
    // Recomputes the texels above every block set since the last call, bottom up, and
    // appends one 1 x 1 region per changed texel.
    void takeRegions(std::vector<TextureRegion>& out);

  private:
    int m_side;
    TexelFormat m_format;
    // m_levels[0]: the blocks' 1 x 1 values (side / 64 square), then each level above.
    std::vector<std::vector<float>> m_levels;
    std::set<std::pair<int, int>> m_dirty; // blocks set since takeRegions
};

} // namespace cumadh::render
