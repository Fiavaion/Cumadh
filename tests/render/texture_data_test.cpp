// Material textures as the GPU takes them (render/texture_data.h, ADR-018).

#include "core/image/image.h"
#include "render/half.h"
#include "render/texture_data.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstring>

using Catch::Matchers::WithinAbs;
using cre::Image;
using cre::PixelType;
using namespace cre::render;

namespace {

Image makeImage(int width, int height, int channels, PixelType type, cre::ColorSpace space) {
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
    Image image = makeImage(3, 2, 3, PixelType::UInt8, cre::ColorSpace::Srgb);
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
    Image image = makeImage(2, 1, 1, PixelType::UInt8, cre::ColorSpace::Srgb);
    (*image.uint8Samples())[0] = 0;
    (*image.uint8Samples())[1] = 255;
    const TextureData colour = textureFromImage(image, true);
    REQUIRE(colour.levels.size() == 2);
    CHECK(byteAt(colour, 1, 0) == 188); // half the light of white, sRGB-encoded
    const TextureData data = textureFromImage(image, false);
    CHECK(byteAt(data, 1, 0) == 128); // half the value
}

TEST_CASE("Textures: 16-bit and float images become half floats", "[render][texture]") {
    Image grey = makeImage(4, 4, 2, PixelType::Float32, cre::ColorSpace::Linear);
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
    Image sixteen = makeImage(1, 1, 3, PixelType::UInt16, cre::ColorSpace::Srgb);
    sixteen.setSample(0, 0, 0, 1.0f);
    CHECK_THAT(halfAt(textureFromImage(sixteen, true), 0, 0), WithinAbs(1.0f, 1e-3f));
    CHECK(textureFromImage(sixteen, true).format == TexelFormat::Rgba16Float);
}
