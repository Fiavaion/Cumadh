// Shared by the GPU paint shaders (ARCHITECTURE ADR-023; paint/gpu_work.h has the C++
// side of every number here: change both together).
//
// Binding 0: the channel's tile pool, every slot exactly the bytes of a paint::Tile (64 x 64
// texels, CHANNELS samples each of TYPE, row-major, alpha last). Binding 1: the job buffer,
// starting with the CPU's own decode and encode tables, then the job's words.
//
// Arithmetic that the CPU reference does in a fixed order and that must round the same way
// here (edge functions, encodings, mip averages) is written into `precise` variables, so no
// compiler fuses a multiply and an add into one rounding (Vulkan's add and multiply are
// correctly rounded; a fused one is not what the CPU computes).

layout(constant_id = 0) const uint TYPE = 0;     // 0: 8-bit, 1: 16-bit, 2: float
layout(constant_id = 1) const uint CHANNELS = 4; // 2 or 4, alpha last
layout(constant_id = 2) const uint SRGB = 0;     // 8-bit colour samples sRGB-encoded

layout(std430, set = 0, binding = 0) buffer Pool {
    uint pool[];
};
layout(std430, set = 0, binding = 1) readonly buffer Job {
    uint job[];
};

const uint kNone = 0xFFFFFFFFu;
const uint kTileSide = 64u;
const uint kTileTexels = 4096u;

const uint T_SRGB_PAINT = 0u;
const uint T_UNORM8 = 256u;
const uint T_THRESHOLDS_PAINT = 512u;
const uint T_SRGB_DISPLAY = 768u;
const uint T_THRESHOLDS_DISPLAY = 1024u;
const uint T_UNORM16 = 1280u;

float jobFloat(uint i) {
    return uintBitsToFloat(job[i]);
}
vec2 jobVec2(uint i) {
    return vec2(jobFloat(i), jobFloat(i + 1u));
}
vec3 jobVec3(uint i) {
    return vec3(jobFloat(i), jobFloat(i + 1u), jobFloat(i + 2u));
}

uint tileWords() {
    uint bytes = kTileTexels * CHANNELS * (TYPE == 0u ? 1u : (TYPE == 1u ? 2u : 4u));
    return bytes / 4u;
}

// ---- Samples of a pool tile ----------------------------------------------------------

uint readSample(uint base, uint index) {
    if (TYPE == 0u) {
        return (pool[base + index / 4u] >> (8u * (index % 4u))) & 0xFFu;
    }
    if (TYPE == 1u) {
        return (pool[base + index / 2u] >> (16u * (index % 2u))) & 0xFFFFu;
    }
    return pool[base + index];
}

// Read-modify-write of one sample: the caller owns every word it writes (a thread paints
// whole words of texels: see paint_dab.comp).
void writeSample(uint base, uint index, uint code) {
    if (TYPE == 0u) {
        uint word = base + index / 4u;
        uint shift = 8u * (index % 4u);
        pool[word] = (pool[word] & ~(0xFFu << shift)) | ((code & 0xFFu) << shift);
    } else if (TYPE == 1u) {
        uint word = base + index / 2u;
        uint shift = 16u * (index % 2u);
        pool[word] = (pool[word] & ~(0xFFFFu << shift)) | ((code & 0xFFFFu) << shift);
    } else {
        pool[base + index] = code;
    }
}

// paint::Tile::load: colour through the sRGB or unorm table, alpha always unorm.
float decodeColour(uint code) {
    if (TYPE == 0u) {
        return jobFloat((SRGB != 0u ? T_SRGB_PAINT : T_UNORM8) + code);
    }
    if (TYPE == 1u) {
        return jobFloat(T_UNORM16 + code);
    }
    return uintBitsToFloat(code);
}

float decodeAlpha(uint code) {
    if (TYPE == 0u) {
        return jobFloat(T_UNORM8 + code);
    }
    if (TYPE == 1u) {
        return jobFloat(T_UNORM16 + code);
    }
    return uintBitsToFloat(code);
}

vec4 loadTexel(uint slot, uint texel) {
    uint base = slot * tileWords();
    uint first = texel * CHANNELS;
    vec4 out_;
    out_.r = decodeColour(readSample(base, first));
    if (CHANNELS == 4u) {
        out_.g = decodeColour(readSample(base, first + 1u));
        out_.b = decodeColour(readSample(base, first + 2u));
    } else {
        out_.g = out_.r;
        out_.b = out_.r;
    }
    out_.a = decodeAlpha(readSample(base, first + CHANNELS - 1u));
    return out_;
}

// paint::linearToSrgbCode: the number of the 255 thresholds at or below the value.
uint encodeSrgbPaint(float linear) {
    if (!(linear > 0.0)) {
        return 0u;
    }
    if (linear >= 1.0) {
        return 255u;
    }
    uint low = 0u;
    uint high = 255u;
    while (low < high) {
        uint middle = (low + high) / 2u;
        if (jobFloat(T_THRESHOLDS_PAINT + middle) <= linear) {
            low = middle + 1u;
        } else {
            high = middle;
        }
    }
    return low;
}

// paint::unitToUInt8 / unitToUInt16: floor(min(x, 1) x max + 0.5), NaN and below 0 give 0.
uint encodeUnit(float value, float maximum) {
    if (!(value > 0.0)) {
        return 0u;
    }
    precise float scaled = (value < 1.0 ? value : 1.0) * maximum;
    precise float rounded = scaled + 0.5;
    return uint(rounded);
}

uint encodeColour(float value) {
    if (TYPE == 0u) {
        return SRGB != 0u ? encodeSrgbPaint(value) : encodeUnit(value, 255.0);
    }
    if (TYPE == 1u) {
        return encodeUnit(value, 65535.0);
    }
    return floatBitsToUint(value);
}

uint encodeAlpha(float value) {
    if (TYPE == 0u) {
        return encodeUnit(value, 255.0);
    }
    if (TYPE == 1u) {
        return encodeUnit(value, 65535.0);
    }
    return floatBitsToUint(value);
}

void storeTexel(uint slot, uint texel, vec4 value) {
    uint base = slot * tileWords();
    uint first = texel * CHANNELS;
    writeSample(base, first, encodeColour(value.r));
    if (CHANNELS == 4u) {
        writeSample(base, first + 1u, encodeColour(value.g));
        writeSample(base, first + 2u, encodeColour(value.b));
    }
    writeSample(base, first + CHANNELS - 1u, encodeAlpha(value.a));
}

// ---- Correctly rounded division and square root ---------------------------------------
//
// The CPU's `/` and std::sqrt round correctly (IEEE 754); Vulkan only promises 2.5 ULP for a
// division and less for a square root, and GPUs use their reciprocal and reciprocal-square-
// root units. Both are refined here (Markstein's method): the remainder is computed exactly
// by Dekker's product (Veltkamp's split, which needs no fused multiply-add: Vulkan does not
// promise one, and lavapipe computes fma() as a multiply and an add), and the correction is
// added by fma(), a single rounding where the GPU fuses it (NVIDIA, AMD, Apple, Intel). Then
// the result is the correctly rounded one for finite, normal operands, so a weight computed
// on the GPU is the CPU's to the last bit (on the RTX 3080 every case of `cumadh
// --smoke-gpu-paint`); without a fused fma it is within an ULP far more often (ADR-023 (c)). Zero, infinite, NaN and subnormal
// cases, and operands so large the split could overflow, keep the hardware's answer.

// a x b = p + e exactly (p the rounded product).
void exactProduct(float a, float b, out float p, out float e) {
    precise float pa = 4097.0 * a; // 2^12 + 1: splits a 24-bit significand in two halves
    precise float ah = pa - (pa - a);
    precise float al = a - ah;
    precise float pb = 4097.0 * b;
    precise float bh = pb - (pb - b);
    precise float bl = b - bh;
    precise float product = a * b;
    precise float error = ((ah * bh - product) + ah * bl + al * bh) + al * bl;
    p = product;
    e = error;
}

bool refinable(float v) {
    float m = abs(v);
    return m >= 1.0e-18 && m <= 1.0e18; // well inside the normal range: the split and the remainder are exact
}

float divide(float a, float b) {
    precise float q = a / b;
    if (q == 0.0 || !refinable(q) || !refinable(b) || !refinable(a)) {
        return q;
    }
    float p;
    float e;
    exactProduct(q, b, p, e);
    precise float r = (a - p) - e; // a - q b, exact (a - p by Sterbenz)
    precise float y = 1.0 / b;
    precise float y2 = y + y * ((1.0 - b * y)); // one Newton step on the reciprocal
    precise float result = fma(r, y2, q);      // one rounding where fma is fused (most GPUs)
    return result;
}

float squareRoot(float x) {
    precise float s = sqrt(x);
    if (!(x > 0.0) || !refinable(x)) {
        return s;
    }
    float p;
    float e;
    exactProduct(s, s, p, e);
    precise float r = (x - p) - e; // x - s s, exact
    precise float h = 0.5 / s;
    precise float result = fma(r, h, s);
    return result;
}

// ---- paint/blend_mode.h ---------------------------------------------------------------

// paintOver: colour `c` laid on texel `t` with coverage `k`.
vec4 paintOver(vec4 t, vec4 c, float k) {
    precise float kept = (1.0 - k) * t.a;
    precise float a = k + kept;
    if (!(a > 0.0)) {
        return vec4(t.rgb, 0.0);
    }
    precise float inverse = divide(1.0, a);
    precise float r = (k * c.r + kept * t.r) * inverse;
    precise float g = (k * c.g + kept * t.g) * inverse;
    precise float b = (k * c.b + kept * t.b) * inverse;
    return vec4(r, g, b, a);
}
