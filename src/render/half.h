#pragma once

// IEEE 754 half-precision floats for GPU textures (VK_FORMAT_R16G16B16A16_SFLOAT and
// R16G16_SFLOAT: sampled and linearly filtered on every Vulkan device, unlike 32-bit
// float formats, whose linear filtering is optional).

#include <bit>
#include <cmath>
#include <cstdint>

namespace cumadh::render {

// Rounds to the nearest half (ties to even). Values beyond the half range become
// infinity, NaN stays NaN, tiny values become subnormal halves or zero.
inline uint16_t floatToHalf(float value) {
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t exponent = (bits >> 23) & 0xFFu;
    uint32_t mantissa = bits & 0x7FFFFFu;
    if (exponent == 0xFFu) { // infinity or NaN
        return static_cast<uint16_t>(sign | 0x7C00u | (mantissa != 0 ? 0x200u : 0u));
    }
    const int e = static_cast<int>(exponent) - 127 + 15;
    if (e >= 31) {
        return static_cast<uint16_t>(sign | 0x7C00u); // overflow: infinity
    }
    if (e <= 0) { // subnormal half or zero
        if (e < -10) {
            return static_cast<uint16_t>(sign);
        }
        mantissa |= 0x800000u; // the implicit leading 1
        const int shift = 14 - e;
        uint32_t half = mantissa >> shift;
        const uint32_t remainder = mantissa & ((1u << shift) - 1u);
        const uint32_t halfway = 1u << (shift - 1);
        if (remainder > halfway || (remainder == halfway && (half & 1u) != 0)) {
            ++half;
        }
        return static_cast<uint16_t>(sign | half);
    }
    uint32_t half = (static_cast<uint32_t>(e) << 10) | (mantissa >> 13);
    const uint32_t remainder = mantissa & 0x1FFFu;
    if (remainder > 0x1000u || (remainder == 0x1000u && (half & 1u) != 0)) {
        ++half; // may carry into the exponent, which is the right rounding (up to infinity)
    }
    return static_cast<uint16_t>(sign | half);
}

inline float halfToFloat(uint16_t half) {
    const uint32_t sign = (half & 0x8000u) != 0 ? 1u : 0u;
    const int exponent = (half >> 10) & 0x1F;
    const uint32_t mantissa = half & 0x3FFu;
    float magnitude = 0.0f;
    if (exponent == 0) {
        magnitude = std::ldexp(static_cast<float>(mantissa), -24);
    } else if (exponent == 31) {
        magnitude = mantissa == 0 ? INFINITY : NAN;
    } else {
        magnitude = std::ldexp(static_cast<float>(mantissa | 0x400u), exponent - 25);
    }
    return sign != 0 ? -magnitude : magnitude;
}

} // namespace cumadh::render
