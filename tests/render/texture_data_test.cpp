// Material textures as the GPU takes them (render/texture_data.h, ADR-018).

#include "core/image/image.h"
#include "render/half.h"
#include "render/texture_data.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <bit>
#include <cstring>

using Catch::Matchers::WithinAbs;
using cumadh::Image;
using cumadh::PixelType;
using namespace cumadh::render;

namespace {

Image makeImage(int width, int height, int channels, PixelType type, cumadh::ColorSpace space) {
    std::string error;
    std::optional<Image> image = Image::create(width, height, channels, type, error, space);
    REQUIRE(image);
    return *image;
}

uint8_t byteAt(const TextureData& data, int level, std::size_t i) {
    return static_cast<uint8_t>(data.levels[static_cast<std::size_t>(level)][i]);
}

float halfAt(const TextureData& data, int level, std::size_t i) {
    uint16_t h = 0;
    std::memcpy(&h, data.levels[static_cast<std::size_t>(level)].data() + i * 2, 2);
    return halfToFloat(h);
}

} // namespace

TEST_CASE("Textures: 8-bit colour keeps its bytes and its sRGB tag", "[render][texture]") {
    Image image = makeImage(3, 2, 3, PixelType::UInt8, cumadh::ColorSpace::Srgb);
    for (std::size_t i = 0; i < image.uint8Samples()->size(); ++i) {
        (*image.uint8Samples())[i] = static_cast<uint8_t>(i * 13);
    }
    const TextureData colour = textureFromImage(image, true);
    CHECK(colour.format == TexelFormat::Rgba8Srgb);
    CHECK(colour.levels.size() == 2); // 3 x 2, then 1 x 1
    CHECK(mipLevelCount(3, 2) == 2);
    REQUIRE(colour.levels[0].size() == 3u * 2u * 4u);
    for (std::size_t p = 0; p < 6; ++p) {
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(byteAt(colour, 0, p * 4 + c) == (*image.uint8Samples())[p * 3 + c]);
        }
        CHECK(byteAt(colour, 0, p * 4 + 3) == 255);
    }
    // A data channel reads the same bytes as values.
    CHECK(textureFromImage(image, false).format == TexelFormat::Rgba8Unorm);
}

TEST_CASE("Textures: sRGB mips average light and data mips average values", "[render][texture]") {
    Image image = makeImage(2, 1, 1, PixelType::UInt8, cumadh::ColorSpace::Srgb);
    (*image.uint8Samples())[0] = 0;
    (*image.uint8Samples())[1] = 255;
    const TextureData colour = textureFromImage(image, true);
    REQUIRE(colour.levels.size() == 2);
    CHECK(byteAt(colour, 1, 0) == 188); // half the light of white, sRGB-encoded
    const TextureData data = textureFromImage(image, false);
    CHECK(byteAt(data, 1, 0) == 128); // half the value
}

TEST_CASE("Textures: 16-bit and float images become half floats", "[render][texture]") {
    Image grey = makeImage(4, 4, 2, PixelType::Float32, cumadh::ColorSpace::Linear);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            grey.setSample(x, y, 0, 2.5f);
            grey.setSample(x, y, 1, 0.5f);
        }
    }
    const TextureData data = textureFromImage(grey, true);
    CHECK(data.format == TexelFormat::Rgba16Float);
    CHECK(texelBytes(data.format) == 8);
    REQUIRE(data.levels.size() == 3);
    for (int level = 0; level < 3; ++level) {
        CHECK(halfAt(data, level, 0) == 2.5f); // grey spread to RGB
        CHECK(halfAt(data, level, 2) == 2.5f);
        CHECK(halfAt(data, level, 3) == 0.5f); // the second channel is alpha
    }
    Image sixteen = makeImage(1, 1, 3, PixelType::UInt16, cumadh::ColorSpace::Srgb);
    sixteen.setSample(0, 0, 0, 1.0f);
    CHECK_THAT(halfAt(textureFromImage(sixteen, true), 0, 0), WithinAbs(1.0f, 1e-3f));
    CHECK(textureFromImage(sixteen, true).format == TexelFormat::Rgba16Float);
}

namespace {

// Block (bx, by) of `image`, kTextureBlock square, its samples copied bit for bit.
Image blockOf(const Image& image, int bx, int by) {
    Image block = makeImage(kTextureBlock, kTextureBlock, image.channels(), image.type(), image.colorSpace());
    for (int y = 0; y < kTextureBlock; ++y) {
        for (int x = 0; x < kTextureBlock; ++x) {
            for (int c = 0; c < image.channels(); ++c) {
                const std::size_t from = image.index(bx * kTextureBlock + x, by * kTextureBlock + y, c);
                const std::size_t to = block.index(x, y, c);
                if (image.type() == PixelType::UInt8) {
                    (*block.uint8Samples())[to] = (*image.uint8Samples())[from];
                } else if (image.type() == PixelType::UInt16) {
                    (*block.uint16Samples())[to] = (*image.uint16Samples())[from];
                } else {
                    (*block.floatSamples())[to] = (*image.floatSamples())[from];
                }
            }
        }
    }
    return block;
}

// Writes `region` into `data` as a GPU copy of it would.
void applyRegion(TextureData& data, const TextureRegion& region) {
    const std::size_t texel = texelBytes(data.format);
    const int width = std::max(1, data.width >> region.level);
    std::vector<std::byte>& level = data.levels[static_cast<std::size_t>(region.level)];
    REQUIRE(region.bytes.size() == static_cast<std::size_t>(region.width) * region.height * texel);
    for (int row = 0; row < region.height; ++row) {
        std::memcpy(level.data() + (static_cast<std::size_t>(region.y + row) * width + region.x) * texel,
                    region.bytes.data() + static_cast<std::size_t>(row) * region.width * texel,
                    static_cast<std::size_t>(region.width) * texel);
    }
}

// Random samples in every block whose index is in `painted` (others zero), as paint
// leaves a composite: colour anywhere, alpha 0 where nothing was painted.
void paintBlocks(Image& image, const std::vector<int>& painted, uint32_t seed) {
    uint32_t state = seed;
    const auto next = [&state] {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / 16777216.0f;
    };
    const int blocks = image.width() / kTextureBlock;
    for (const int b : painted) {
        const int bx = b % blocks;
        const int by = b / blocks;
        for (int y = 0; y < kTextureBlock; ++y) {
            for (int x = 0; x < kTextureBlock; ++x) {
                for (int c = 0; c < image.channels(); ++c) {
                    const float v = image.type() == PixelType::Float32 ? next() * 3.0f - 1.0f : next();
                    image.setSample(bx * kTextureBlock + x, by * kTextureBlock + y, c, v);
                }
            }
        }
    }
}

// Blocks `blocks` of `image` sent as partial updates into `data`.
void sendBlocks(TextureData& data, BlockPyramid& pyramid, const Image& image, const std::vector<int>& blocks,
                bool colour) {
    const int perSide = image.width() / kTextureBlock;
    std::vector<TextureRegion> regions;
    for (const int b : blocks) {
        std::array<float, 4> top{};
        blockLevels(blockOf(image, b % perSide, b / perSide), b % perSide, b / perSide, colour, regions, top);
        pyramid.setTop(b % perSide, b / perSide, top);
    }
    pyramid.takeRegions(regions);
    for (const TextureRegion& region : regions) {
        applyRegion(data, region);
    }
}

} // namespace

TEST_CASE("Textures: block updates give the bytes of a full upload at every level",
          "[render][texture][paint]") {
    // The M4 paint slice uploads only the 64 x 64 tiles a dab changed, with their mip
    // texels: starting from an all-zero texture they must give exactly what uploading
    // the whole composite gives, at every level, and so again after more blocks change.
    // Mutants: a block's mips from quantised bytes instead of floats; the pyramid's
    // parents averaged in another order; a block's level offsets wrong.
    struct Case {
        int channels;
        PixelType type;
        cumadh::ColorSpace space;
        bool colour;
    };
    const Case cases[] = {
        {4, PixelType::UInt8, cumadh::ColorSpace::Srgb, true},      // Diffuse
        {2, PixelType::UInt8, cumadh::ColorSpace::Linear, false},   // Gloss
        {2, PixelType::Float32, cumadh::ColorSpace::Linear, false}, // Bump
        {4, PixelType::UInt16, cumadh::ColorSpace::Linear, false},  // Normal
        {4, PixelType::Float32, cumadh::ColorSpace::Linear, true},  // Emissive
    };
    constexpr int kSide = 512;
    for (const Case& c : cases) {
        Image image = makeImage(kSide, kSide, c.channels, c.type, c.space);
        paintBlocks(image, {0, 9, 10, 27, 63}, 7u);
        const TextureData full = textureFromImage(image, c.colour);
        TextureData partial;
        partial.width = kSide;
        partial.height = kSide;
        partial.format = texelFormatFor(c.type, c.space, c.colour);
        REQUIRE(partial.format == full.format);
        for (int level = 0; level < mipLevelCount(kSide, kSide); ++level) {
            const auto size = static_cast<std::size_t>(std::max(1, kSide >> level));
            partial.levels.emplace_back(size * size * texelBytes(partial.format), std::byte{0});
        }
        BlockPyramid pyramid(kSide, partial.format);
        sendBlocks(partial, pyramid, image, {0, 9, 10, 27, 63}, c.colour);
        REQUIRE(partial.levels.size() == full.levels.size());
        for (std::size_t level = 0; level < full.levels.size(); ++level) {
            CHECK(partial.levels[level] == full.levels[level]);
        }
        // Some blocks change (one goes back to zero), the others stay.
        paintBlocks(image, {9, 40}, 99u);
        for (int y = 0; y < kTextureBlock; ++y) {
            for (int x = 0; x < kTextureBlock; ++x) {
                for (int ch = 0; ch < c.channels; ++ch) {
                    image.setSample(27 % 8 * kTextureBlock + x, 27 / 8 * kTextureBlock + y, ch, 0.0f);
                }
            }
        }
        sendBlocks(partial, pyramid, image, {9, 27, 40}, c.colour);
        const TextureData again = textureFromImage(image, c.colour);
        for (std::size_t level = 0; level < again.levels.size(); ++level) {
            CHECK(partial.levels[level] == again.levels[level]);
        }
    }
}

TEST_CASE("Textures: the sRGB mip encoder gives the formula's byte for every float", "[render][texture]") {
    // The table-driven encoder (texture_data.cpp) against the formula: at every threshold
    // and its float neighbours, and across [0, 1] in small steps. Mutant: a threshold one
    // float high.
    uint32_t mismatches = 0;
    for (uint32_t i = 0; i <= (1u << 24); i += 7) {
        const float x = static_cast<float>(i) / static_cast<float>(1u << 24);
        mismatches += linearToSrgbByte(x) == referenceSrgbByte(x) ? 0 : 1;
    }
    for (int code = 1; code < 256; ++code) {
        // The first float at or above the code's threshold, and the float below it.
        uint32_t low = 0;
        uint32_t high = std::bit_cast<uint32_t>(1.0f);
        while (high - low > 1) {
            const uint32_t middle = low + (high - low) / 2;
            (referenceSrgbByte(std::bit_cast<float>(middle)) >= code ? high : low) = middle;
        }
        for (const uint32_t bits : {high - 1, high, high + 1}) {
            const float x = std::bit_cast<float>(bits);
            mismatches += linearToSrgbByte(x) == referenceSrgbByte(x) ? 0 : 1;
        }
    }
    CHECK(mismatches == 0);
    CHECK(linearToSrgbByte(-1.0f) == 0);
    CHECK(linearToSrgbByte(2.0f) == 255);
}
