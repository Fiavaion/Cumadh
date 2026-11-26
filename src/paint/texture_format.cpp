#include "paint/texture_format.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cumadh::paint {
namespace detail {
namespace {

SrgbTables makeSrgbTables() {
    SrgbTables t;
    for (int code = 0; code < 256; ++code) {
        t.decode[static_cast<std::size_t>(code)] = srgbToLinear(static_cast<float>(code) / 255.0f);
    }
    for (int k = 0; k < 255; ++k) {
        const double midpoint = (static_cast<double>(k) + 0.5) / 255.0;
        const double linear =
            midpoint <= 0.04045 ? midpoint / 12.92 : std::pow((midpoint + 0.055) / 1.055, 2.4);
        t.thresholds[static_cast<std::size_t>(k)] = static_cast<float>(linear);
    }
    for (int i = 0; i <= SrgbTables::kBins; ++i) {
        const float value = static_cast<float>(i) / static_cast<float>(SrgbTables::kBins);
        const auto above = std::upper_bound(t.thresholds.begin(), t.thresholds.end(), value);
        t.start[static_cast<std::size_t>(i)] = static_cast<uint8_t>(above - t.thresholds.begin());
    }
    return t;
}

} // namespace

const SrgbTables kSrgb = makeSrgbTables();

} // namespace detail

bool validFormat(const TextureFormat& format, std::string& error) {
    if (format.channels != 2 && format.channels != 4) {
        error = "a paint texture has 2 (value, alpha) or 4 (RGBA) channels";
        return false;
    }
    if (format.colorSpace == ColorSpace::Srgb && format.type != PixelType::UInt8) {
        error = "only 8-bit paint textures may be sRGB; 16-bit and float ones are linear";
        return false;
    }
    return true;
}

float srgbToLinear(float encoded) {
    const double e = static_cast<double>(encoded);
    return static_cast<float>(e <= 0.04045 ? e / 12.92 : std::pow((e + 0.055) / 1.055, 2.4));
}

} // namespace cumadh::paint
