#pragma once

// Paint layer blend modes (MUDBOX_PARITY §7 "Paint layers: ... blend modes: Normal,
// Multiply, Screen, Overlay, Add, Subtract, Darken, Lighten, Hard Light, Soft Light,
// Difference") and the two compositing operators paint uses (ADR-019).
//
// Space: everything here works on linear values (texture_format.h decodes sRGB first),
// so Multiply darkens and Add brightens by the physical amounts a lit render shows. The
// formulas are the W3C "Compositing and Blending Level 1" ones (Separable blend modes),
// per colour channel, with b the backdrop (the layers below) and s the layer:
//
//   Normal      B = s
//   Multiply    B = b s
//   Screen      B = b + s - b s
//   Overlay     B = HardLight(s, b)                    (the arguments swapped)
//   Add         B = b + s                              (Linear Dodge)
//   Subtract    B = b - s
//   Darken      B = min(b, s)
//   Lighten     B = max(b, s)
//   HardLight   B = s <= 0.5 ? Multiply(b, 2 s) : Screen(b, 2 s - 1)
//   SoftLight   B = s <= 0.5 ? b - (1 - 2 s) b (1 - b)
//                            : b + (2 s - 1) (D(b) - b),
//               D(b) = b <= 0.25 ? ((16 b - 12) b + 4) b : sqrt(b)
//   Difference  B = |b - s|
//
// Add and Subtract are not clamped here: a float texture keeps the result (a bump layer
// subtracts height), an integer one clamps when the result is stored. Screen, Overlay,
// Hard Light and Soft Light assume values in [0, 1].
//
// Layer compositing (compositeLayer), W3C source-over with blending, non-premultiplied
// in and out, where as = the layer texel's alpha x the layer's opacity and ab the
// backdrop's alpha:
//   ao = as + ab (1 - as)
//   co = [ (1 - ab) as s + ab as B(b, s) + (1 - as) ab b ] / ao      (0 when ao = 0)
// A layer over nothing (ab = 0) shows its own colour whatever the mode; over an opaque
// backdrop the colour is (1 - as) b + as B(b, s). A two-channel texture blends its value
// the same way (its g and b repeat r).
//
// Painting (paintOver): putting colour c with coverage k on texel (t, at), the "over"
// operator a brush uses:
//   a' = k + at (1 - k)
//   t' = [ k c + (1 - k) at t ] x (1 / a')                           (t when a' = 0)
// so an opaque texel moves to c by k, and an empty one takes c with alpha k.

#include "paint/texture_format.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace cumadh::paint {

enum class BlendMode : uint8_t {
    Normal,
    Multiply,
    Screen,
    Overlay,
    Add,
    Subtract,
    Darken,
    Lighten,
    HardLight,
    SoftLight,
    Difference,
};

// Every mode, in the order above.
std::span<const BlendMode> allBlendModes();
// "normal", "multiply", ..., "hardLight", "softLight", "difference": stored in files.
std::string_view blendModeId(BlendMode mode);
std::optional<BlendMode> blendModeFromId(std::string_view id);
// "Normal", "Multiply", ..., "Hard Light": shown in the UI.
std::string_view blendModeName(BlendMode mode);

// Inline: they run per texel of every dab and every composite.
namespace detail {

inline float multiply(float b, float s) { return b * s; }
inline float screen(float b, float s) { return b + s - b * s; }
inline float hardLight(float b, float s) {
    return s <= 0.5f ? multiply(b, 2.0f * s) : screen(b, 2.0f * s - 1.0f);
}

inline float softLight(float b, float s) {
    if (s <= 0.5f) {
        return b - (1.0f - 2.0f * s) * b * (1.0f - b);
    }
    const float d = b <= 0.25f ? ((16.0f * b - 12.0f) * b + 4.0f) * b : std::sqrt(b);
    return b + (2.0f * s - 1.0f) * (d - b);
}

} // namespace detail

// B(b, s) for one channel.
inline float blendChannel(BlendMode mode, float backdrop, float source) {
    const float b = backdrop;
    const float s = source;
    switch (mode) {
    case BlendMode::Normal: return s;
    case BlendMode::Multiply: return detail::multiply(b, s);
    case BlendMode::Screen: return detail::screen(b, s);
    case BlendMode::Overlay: return detail::hardLight(s, b);
    case BlendMode::Add: return b + s;
    case BlendMode::Subtract: return b - s;
    case BlendMode::Darken: return std::fmin(b, s);
    case BlendMode::Lighten: return std::fmax(b, s);
    case BlendMode::HardLight: return detail::hardLight(b, s);
    case BlendMode::SoftLight: return detail::softLight(b, s);
    case BlendMode::Difference: return std::fabs(b - s);
    }
    return s;
}

// The layer texel `source` with `opacity` composited onto `backdrop` (see above).
inline Rgba compositeLayer(BlendMode mode, const Rgba& backdrop, const Rgba& source, float opacity) {
    const float as = source.a * opacity;
    const float ab = backdrop.a;
    const float ao = as + ab * (1.0f - as);
    if (!(ao > 0.0f)) {
        return {};
    }
    const float onlySource = (1.0f - ab) * as;
    const float both = ab * as;
    const float onlyBackdrop = (1.0f - as) * ab;
    const auto channel = [&](float b, float s) {
        return (onlySource * s + both * blendChannel(mode, b, s) + onlyBackdrop * b) / ao;
    };
    return {channel(backdrop.r, source.r), channel(backdrop.g, source.g), channel(backdrop.b, source.b), ao};
}

// Colour `colour` (its r, g, b) laid on `texel` with coverage `amount` in [0, 1].
inline Rgba paintOver(const Rgba& texel, const Rgba& colour, float amount) {
    const float k = amount;
    const float kept = (1.0f - k) * texel.a;
    const float a = k + kept;
    if (!(a > 0.0f)) {
        return {texel.r, texel.g, texel.b, 0.0f};
    }
    const float inverse = 1.0f / a;
    return {(k * colour.r + kept * texel.r) * inverse, (k * colour.g + kept * texel.g) * inverse,
            (k * colour.b + kept * texel.b) * inverse, a};
}

} // namespace cumadh::paint
