#pragma once

// What a paint texel holds, and how its stored samples turn into colour arithmetic and
// back (PRD M4 "texture painting"; ARCHITECTURE ADR-019).
//
// Every paint texture (a layer's texels, a channel's composite) has one TextureFormat:
//   - `channels` 4: red, green, blue, alpha; 2: a value and alpha (Gloss, Bump, ...).
//     Alpha is always last and always linear: it is the layer's coverage, what paint
//     added there (0 where nothing was ever painted).
//   - `type`: 8-bit, 16-bit or 32-bit float samples (cumadh::PixelType).
//   - `colorSpace`: Srgb is allowed only with 8-bit samples (the colour channels hold
//     sRGB-encoded codes, what 8-bit colour images usually hold); 16-bit and float
//     textures are always linear.
//
// All arithmetic (brush blending, layer blend modes) is done on linear floats in a Rgba:
//   decode   8-bit sRGB colour: a 256-entry table (the IEC 61966-2-1 curve,
//            evaluated in double and rounded to float once per code);
//            8-bit linear and alpha: code / 255; 16-bit: code / 65535; float: as stored.
//   encode   8-bit sRGB colour: the number of the 255 thresholds srgbToLinear((k + 0.5)
//            / 255) at or below the value, which is round(encode(x) x 255) without
//            evaluating pow per texel;
//            8-bit / 16-bit linear: floor(clamp(x, 0, 1) x max + 0.5); NaN gives 0;
//            float: stored as given (bump heights and HDR emission may leave [0, 1]).
// A two-channel texel decodes to (v, v, v, alpha) and stores the red component.
//
// Decoding and re-encoding an untouched integer texel gives back its bits (the tests
// check every 8-bit code), so blending a layer at weight 0 changes nothing.

#include "core/image/image.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace cumadh::paint {

// A linear colour and its alpha (coverage), the unit of every paint computation.
struct Rgba {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 0.0f;

    friend bool operator==(const Rgba&, const Rgba&) = default;
};

// Per channel, alpha too: a + (b - a) * t.
inline Rgba lerp(const Rgba& a, const Rgba& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

struct TextureFormat {
    PixelType type = PixelType::UInt8;
    int channels = 4; // 2 or 4, alpha last
    ColorSpace colorSpace = ColorSpace::Srgb;

    friend bool operator==(const TextureFormat&, const TextureFormat&) = default;
};

// Whether `format` is one of the combinations above; `error` says why not.
bool validFormat(const TextureFormat& format, std::string& error);

// The sRGB transfer function, encoded to linear, on one value in [0, 1] (IEC 61966-2-1).
float srgbToLinear(float encoded);

namespace detail {
// The tables behind the 8-bit sRGB codec, built once at start-up (texture_format.cpp).
struct SrgbTables {
    std::array<float, 256> decode{};
    // thresholds[k]: the smallest linear value that encodes to code k + 1 or above.
    std::array<float, 255> thresholds{};
    // start[i]: the code of the value i / kBins, where the walk for values in bin i
    // starts; a bin spans at most a few codes.
    static constexpr int kBins = 4096;
    std::array<uint8_t, kBins + 1> start{};
};
extern const SrgbTables kSrgb;
} // namespace detail

// Decoded value of each 8-bit sRGB code.
inline float srgbCodeToLinear(uint8_t code) { return detail::kSrgb.decode[code]; }

// The 8-bit sRGB code for a linear value, as described at the top of this file: the
// number of thresholds at or below the value, found from the value's bin by a short
// walk (the same result as a binary search over the thresholds).
inline uint8_t linearToSrgbCode(float linear) {
    if (!(linear > 0.0f)) { // also NaN
        return 0;
    }
    if (linear >= 1.0f) {
        return 255;
    }
    const detail::SrgbTables& t = detail::kSrgb;
    const auto bin = static_cast<std::size_t>(linear * static_cast<float>(detail::SrgbTables::kBins));
    std::size_t code = t.start[bin];
    while (code > 0 && t.thresholds[code - 1] > linear) {
        --code; // the product rounded up into the next bin
    }
    while (code < 255 && t.thresholds[code] <= linear) {
        ++code;
    }
    return static_cast<uint8_t>(code);
}

// Integer encodings of a linear value: floor(clamp(x, 0, 1) x max + 0.5), NaN gives 0.
inline uint8_t unitToUInt8(float value) {
    if (!(value > 0.0f)) {
        return 0;
    }
    return static_cast<uint8_t>((value < 1.0f ? value : 1.0f) * 255.0f + 0.5f);
}
inline uint16_t unitToUInt16(float value) {
    if (!(value > 0.0f)) {
        return 0;
    }
    return static_cast<uint16_t>((value < 1.0f ? value : 1.0f) * 65535.0f + 0.5f);
}

} // namespace cumadh::paint
