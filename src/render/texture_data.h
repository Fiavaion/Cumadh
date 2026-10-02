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

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cre {
class Image;
}

namespace cre::render {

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

} // namespace cre::render
