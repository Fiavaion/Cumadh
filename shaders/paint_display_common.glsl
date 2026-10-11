// The display texture's encodings (render/texture_data.cpp textureFromImage, blockLevels,
// BlockPyramid), shared by paint_display.comp and paint_pyramid.comp. Each mip texel is
// written into binding 3 (the display scratch) as the bytes vkCmdCopyBufferToImage takes: one
// word per RGBA8 texel, two per RGBA16F texel.

layout(constant_id = 7) const uint DISPLAY_FORMAT = 0; // render::TexelFormat: 0 RGBA8 sRGB, 1 RGBA8, 2 RGBA16F

layout(std430, set = 0, binding = 3) buffer Scratch {
    uint scratch[];
};
layout(std430, set = 0, binding = 4) buffer Pyramid {
    float pyramid[];
};

uint displayTexelWords() {
    return DISPLAY_FORMAT == 2u ? 2u : 1u;
}

// render::floatToHalf: round to nearest even, overflow to infinity, subnormal halves.
uint floatToHalf(float value) {
    uint bits = floatBitsToUint(value);
    uint sign = (bits >> 16u) & 0x8000u;
    uint exponent = (bits >> 23u) & 0xFFu;
    uint mantissa = bits & 0x7FFFFFu;
    if (exponent == 0xFFu) {
        return sign | 0x7C00u | (mantissa != 0u ? 0x200u : 0u);
    }
    int e = int(exponent) - 127 + 15;
    if (e >= 31) {
        return sign | 0x7C00u;
    }
    if (e <= 0) {
        if (e < -10) {
            return sign;
        }
        mantissa |= 0x800000u;
        uint shift = uint(14 - e);
        uint half_ = mantissa >> shift;
        uint remainder = mantissa & ((1u << shift) - 1u);
        uint halfway = 1u << (shift - 1u);
        if (remainder > halfway || (remainder == halfway && (half_ & 1u) != 0u)) {
            ++half_;
        }
        return sign | half_;
    }
    uint half_ = (uint(e) << 10u) | (mantissa >> 13u);
    uint remainder = mantissa & 0x1FFFu;
    if (remainder > 0x1000u || (remainder == 0x1000u && (half_ & 1u) != 0u)) {
        ++half_;
    }
    return sign | half_;
}

// render::linearToSrgbByte for values >= 0: the number of the display thresholds at or below.
uint displaySrgbByte(float linear) {
    if (!(linear >= 0.0)) {
        return 0u; // the formula clamps below 0 to 0 (NaN cannot come from paint)
    }
    uint low = 0u;
    uint high = 255u;
    while (low < high) {
        uint middle = (low + high) / 2u;
        if (jobFloat(T_THRESHOLDS_DISPLAY + middle) <= linear) {
            low = middle + 1u;
        } else {
            high = middle;
        }
    }
    return low;
}

// std::lround(clamp(v, 0, 1) x 255) without a rounding mode's surprises: floor, then up
// when the fraction is at least a half (exact: both are exact for these values).
uint unorm8Byte(float value) {
    precise float scaled = clamp(value, 0.0, 1.0) * 255.0;
    float whole = floor(scaled);
    precise float fraction = scaled - whole;
    return uint(whole) + (fraction >= 0.5 ? 1u : 0u);
}

// One level >= 1 texel of `rgba` (linear floats) into the scratch at word `at`.
void writeLevelTexel(uint at, vec4 rgba) {
    if (DISPLAY_FORMAT == 2u) {
        scratch[at] = floatToHalf(rgba.r) | (floatToHalf(rgba.g) << 16u);
        scratch[at + 1u] = floatToHalf(rgba.b) | (floatToHalf(rgba.a) << 16u);
        return;
    }
    bool srgb = DISPLAY_FORMAT == 0u;
    uint r = srgb ? displaySrgbByte(rgba.r) : unorm8Byte(rgba.r);
    uint g = srgb ? displaySrgbByte(rgba.g) : unorm8Byte(rgba.g);
    uint b = srgb ? displaySrgbByte(rgba.b) : unorm8Byte(rgba.b);
    uint a = unorm8Byte(rgba.a);
    scratch[at] = r | (g << 8u) | (b << 16u) | (a << 24u);
}

vec4 average4(vec4 a, vec4 b, vec4 c, vec4 d) {
    precise vec4 sum = a + b + c + d;
    precise vec4 value = 0.25 * sum;
    return value;
}
