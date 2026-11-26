// Blend mode formulas, the compositing and painting operators, and the texel codec
// (paint/blend_mode.h, paint/texture_format.h, paint/tile.h; ADR-019).

#include "paint/blend_mode.h"
#include "paint/texture_format.h"
#include "paint/tile.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cmath>
#include <cstdint>
#include <random>

namespace cumadh::paint {
namespace {

TEST_CASE("Blend modes: each formula at a dark backdrop under a light source", "[paint][blend]") {
    // b = 0.25, s = 0.75: every result is exact in binary.
    const float b = 0.25f;
    const float s = 0.75f;
    CHECK(blendChannel(BlendMode::Normal, b, s) == 0.75f);
    CHECK(blendChannel(BlendMode::Multiply, b, s) == 0.1875f);
    CHECK(blendChannel(BlendMode::Screen, b, s) == 0.8125f);
    CHECK(blendChannel(BlendMode::Overlay, b, s) == 0.375f); // b <= 0.5: 2 b s
    CHECK(blendChannel(BlendMode::Add, b, s) == 1.0f);
    CHECK(blendChannel(BlendMode::Subtract, b, s) == -0.5f); // not clamped here
    CHECK(blendChannel(BlendMode::Darken, b, s) == 0.25f);
    CHECK(blendChannel(BlendMode::Lighten, b, s) == 0.75f);
    CHECK(blendChannel(BlendMode::HardLight, b, s) == 0.625f); // s > 0.5: Screen(b, 2 s - 1)
    CHECK(blendChannel(BlendMode::SoftLight, b, s) == 0.375f); // D(0.25) = 0.5
    CHECK(blendChannel(BlendMode::Difference, b, s) == 0.5f);
}

TEST_CASE("Blend modes: the other branch of Overlay Hard Light and Soft Light", "[paint][blend]") {
    const float b = 0.75f;
    const float s = 0.25f;
    CHECK(blendChannel(BlendMode::Overlay, b, s) == 0.625f);   // b > 0.5: Screen(s, 2 b - 1)
    CHECK(blendChannel(BlendMode::HardLight, b, s) == 0.375f); // s <= 0.5: b 2 s
    CHECK(blendChannel(BlendMode::SoftLight, b, s) == 0.65625f);
    CHECK(blendChannel(BlendMode::Difference, b, s) == 0.5f);
    CHECK(blendChannel(BlendMode::Subtract, b, s) == 0.5f);
    // Soft Light above b = 0.25 uses sqrt(b).
    CHECK(blendChannel(BlendMode::SoftLight, 0.64f, 1.0f) == Catch::Approx(0.8f).margin(1e-6));
}

TEST_CASE("Blend modes: ids and names round-trip", "[paint][blend]") {
    REQUIRE(allBlendModes().size() == 11);
    for (const BlendMode mode : allBlendModes()) {
        CHECK(blendModeFromId(blendModeId(mode)) == mode);
        CHECK(!blendModeName(mode).empty());
    }
    CHECK(blendModeFromId("hardLight") == BlendMode::HardLight);
    CHECK_FALSE(blendModeFromId("colorDodge").has_value());
}

TEST_CASE("Compositing: over nothing a layer shows its own colour in every mode", "[paint][blend]") {
    const Rgba source{0.2f, 0.4f, 0.8f, 1.0f};
    for (const BlendMode mode : allBlendModes()) {
        const Rgba out = compositeLayer(mode, Rgba{}, source, 0.5f);
        CHECK(out.r == source.r);
        CHECK(out.g == source.g);
        CHECK(out.b == source.b);
        CHECK(out.a == 0.5f); // alpha x opacity
    }
}

TEST_CASE("Compositing: over an opaque backdrop the result is the mix of b and B by alpha",
          "[paint][blend]") {
    const Rgba backdrop{0.25f, 0.5f, 1.0f, 1.0f};
    const Rgba source{0.75f, 0.5f, 0.25f, 1.0f};
    for (const BlendMode mode : allBlendModes()) {
        const Rgba out = compositeLayer(mode, backdrop, source, 0.5f);
        CHECK(out.a == 1.0f);
        CHECK(out.r == Catch::Approx(0.5f * 0.25f + 0.5f * blendChannel(mode, 0.25f, 0.75f)));
        CHECK(out.g == Catch::Approx(0.5f * 0.5f + 0.5f * blendChannel(mode, 0.5f, 0.5f)));
        CHECK(out.b == Catch::Approx(0.5f * 1.0f + 0.5f * blendChannel(mode, 1.0f, 0.25f)));
    }
}

TEST_CASE("Compositing: partial alphas follow the W3C source-over expression", "[paint][blend]") {
    const Rgba backdrop{0.6f, 0.6f, 0.6f, 0.5f};
    const Rgba source{0.2f, 0.2f, 0.2f, 0.8f};
    const double as = 0.8 * 0.5; // opacity 0.5
    const double ab = 0.5;
    const double ao = as + ab * (1.0 - as);
    const double b = 0.6;
    const double s = 0.2;
    const double multiply = b * s;
    const double expected = ((1.0 - ab) * as * s + ab * as * multiply + (1.0 - as) * ab * b) / ao;
    const Rgba out = compositeLayer(BlendMode::Multiply, backdrop, source, 0.5f);
    CHECK(out.a == Catch::Approx(ao).margin(1e-6));
    CHECK(out.r == Catch::Approx(expected).margin(1e-6));
    // Nothing on nothing stays nothing.
    CHECK(compositeLayer(BlendMode::Screen, Rgba{}, Rgba{}, 1.0f) == Rgba{});
}

TEST_CASE("Painting: the over operator on empty and opaque texels", "[paint][blend]") {
    const Rgba red{1.0f, 0.0f, 0.0f, 1.0f};
    const Rgba empty = paintOver(Rgba{}, red, 0.25f);
    CHECK(empty == Rgba{1.0f, 0.0f, 0.0f, 0.25f});
    const Rgba opaque = paintOver(Rgba{0.0f, 0.0f, 1.0f, 1.0f}, red, 0.25f);
    CHECK(opaque.a == 1.0f);
    CHECK(opaque.r == 0.25f);
    CHECK(opaque.b == 0.75f);
    // Nothing laid on nothing keeps the colour and stays transparent.
    CHECK(paintOver(Rgba{0.5f, 0.5f, 0.5f, 0.0f}, red, 0.0f) == Rgba{0.5f, 0.5f, 0.5f, 0.0f});
}

TEST_CASE("Codec: every 8-bit sRGB code decodes and encodes back to itself", "[paint][codec]") {
    for (int code = 0; code < 256; ++code) {
        const auto c = static_cast<uint8_t>(code);
        CHECK(linearToSrgbCode(srgbCodeToLinear(c)) == c);
    }
    CHECK(srgbCodeToLinear(0) == 0.0f);
    CHECK(srgbCodeToLinear(255) == 1.0f);
}

TEST_CASE("Codec: each sRGB code starts exactly at its rounding threshold", "[paint][codec]") {
    for (int k = 0; k < 255; ++k) {
        const double midpoint = (k + 0.5) / 255.0;
        const auto threshold = static_cast<float>(
            midpoint <= 0.04045 ? midpoint / 12.92 : std::pow((midpoint + 0.055) / 1.055, 2.4));
        INFO("code " << k);
        CHECK(linearToSrgbCode(threshold) == k + 1);
        CHECK(linearToSrgbCode(std::nextafter(threshold, 0.0f)) == k);
    }
}

TEST_CASE("Codec: the sRGB encoder rounds as round(encode(x) x 255)", "[paint][codec]") {
    std::mt19937 random(7);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (int i = 0; i < 20000; ++i) {
        const double x = unit(random);
        const double encoded = x <= 0.0031308 ? x * 12.92 : 1.055 * std::pow(x, 1.0 / 2.4) - 0.055;
        const double scaled = encoded * 255.0;
        if (std::fabs(scaled - std::floor(scaled) - 0.5) < 1e-3) {
            continue; // too near a rounding boundary for float input to decide
        }
        CHECK(linearToSrgbCode(static_cast<float>(x)) == static_cast<uint8_t>(std::floor(scaled + 0.5)));
    }
    CHECK(linearToSrgbCode(-1.0f) == 0);
    CHECK(linearToSrgbCode(2.0f) == 255);
    CHECK(linearToSrgbCode(std::nanf("")) == 0);
}

TEST_CASE("Codec: integer encodings round to nearest and clamp", "[paint][codec]") {
    CHECK(unitToUInt8(0.5f) == 128);
    CHECK(unitToUInt8(1.5f) == 255);
    CHECK(unitToUInt8(-0.5f) == 0);
    CHECK(unitToUInt8(std::nanf("")) == 0);
    CHECK(unitToUInt16(0.5f) == 32768);
    CHECK(unitToUInt16(1.0f) == 65535);
}

TEST_CASE("Tile: store then load keeps the stored bits in every format", "[paint][codec]") {
    std::mt19937 random(11);
    const TextureFormat formats[] = {
        {PixelType::UInt8, 4, ColorSpace::Srgb},     {PixelType::UInt8, 2, ColorSpace::Linear},
        {PixelType::UInt16, 4, ColorSpace::Linear},  {PixelType::Float32, 4, ColorSpace::Linear},
        {PixelType::Float32, 2, ColorSpace::Linear},
    };
    for (const TextureFormat& format : formats) {
        Tile tile(format);
        REQUIRE(tile.isZero());
        // Random samples straight into storage; load + store must give the same bits.
        if (auto* u8 = tile.uint8Samples()) {
            for (auto& s : *u8) {
                s = static_cast<uint8_t>(random());
            }
        } else if (auto* u16 = tile.uint16Samples()) {
            for (auto& s : *u16) {
                s = static_cast<uint16_t>(random());
            }
        } else {
            std::uniform_real_distribution<float> any(-4.0f, 4.0f);
            for (auto& s : *tile.floatSamples()) {
                s = any(random);
            }
            (*tile.floatSamples())[0] = -0.0f;
        }
        Tile copy(format);
        for (int texel = 0; texel < kTileTexels; ++texel) {
            Rgba value = tile.load(texel);
            if (format.channels == 2) {
                value.g = value.b = 0.0f; // a two-channel texel stores the red component only
            }
            copy.store(texel, value);
        }
        CHECK(copy == tile);
        CHECK_FALSE(tile.isZero());
    }
}

TEST_CASE("Tile: equality is by bits and a missing tile equals a zero one", "[paint][codec]") {
    const TextureFormat format{PixelType::Float32, 2, ColorSpace::Linear};
    Tile zero(format);
    Tile negativeZero(format);
    (*negativeZero.floatSamples())[5] = -0.0f;
    CHECK_FALSE(zero == negativeZero);
    CHECK(sameContent(nullptr, &zero));
    CHECK_FALSE(sameContent(nullptr, &negativeZero));
    CHECK(sameContent(nullptr, nullptr));
}

} // namespace
} // namespace cumadh::paint
