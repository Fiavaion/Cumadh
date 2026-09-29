#pragma once

// BrushPreset (ARCHITECTURE §4): the parameters every sculpt brush shares
// (MUDBOX_PARITY §3 "Common properties"), as data that round-trips through JSON. The
// brush operators themselves (Sculpt, Smooth, ...) come with multires and the BVH.
//
// File format (every member but "format", "version" and "name" may be left out, and
// then takes the default below):
//
//   {
//     "format": "cre-brush-preset", "version": 1,
//     "name": "Sculpt",
//     "size": 15, "strength": 25,
//     "falloff": [[0, 1], [0.5, 0.5], [1, 0]],
//     "spacing": 0.1,
//     "steadyStroke": { "enabled": false, "distance": 40 },
//     "smoothing": 0,
//     "sizeOnPressure": { "enabled": false, "curve": [[0, 0], [1, 1]] },
//     "strengthOnPressure": { "enabled": true, "curve": [[0, 0], [1, 1]] }
//   }
//
// Mirror, stamp, direction and the other §3 properties arrive with the features that
// use them.

#include "sculpt/falloff_curve.h"

#include <optional>
#include <string>
#include <string_view>

namespace cre::sculpt {

// MUDBOX_PARITY §3 "Strength on Pressure, Size on Pressure": when enabled, the pen
// pressure (x) is mapped through `curve` to a factor (y) on the brush's size or strength.
struct PressureMapping {
    bool enabled = false;
    FalloffCurve curve = linearPressureCurve();

    friend bool operator==(const PressureMapping&, const PressureMapping&) = default;
};

struct BrushPreset {
    std::string name = "Sculpt";

    // §3 Size: the brush radius in screen pixels (§3 "Size is in screen pixels by
    // default"; world units come with the world-space stroke mapping). §3 table: the
    // Sculpt tool defaults to 15. Range (0, kMaxSize].
    float size = 15.0f;
    // §3 Strength, 0-100; the Sculpt tool defaults to 25. A dab's strength is this
    // divided by 100 (times the pressure mapping when enabled).
    float strength = 25.0f;

    // §4: the falloff curve, stored per brush.
    FalloffCurve falloff = defaultFalloff();

    // §3 Stamp Spacing: the distance between dabs as a fraction of the dab radius, so
    // 0.1 puts dabs a tenth of a radius apart. Range [kMinSpacing, kMaxSpacing].
    float spacing = 0.1f;

    // §3 Steady Stroke (on/off, distance): the brush trails the pointer on a string of
    // this length in screen pixels and only moves when the string is pulled taut.
    bool steadyStroke = false;
    float steadyStrokeDistance = 40.0f;

    // Stroke smoothing (PRD M2): the half width in screen pixels of the moving average
    // applied to the stroke path. 0 turns it off. Range [0, kMaxSmoothing].
    float smoothing = 0.0f;

    // §3 Size on Pressure, Strength on Pressure.
    PressureMapping sizeOnPressure{false, linearPressureCurve()};
    PressureMapping strengthOnPressure{true, linearPressureCurve()};

    static constexpr float kMaxSize = 10000.0f;
    static constexpr float kMinSpacing = 0.01f;
    static constexpr float kMaxSpacing = 10.0f;
    static constexpr float kMaxSteadyStrokeDistance = 1000.0f;
    static constexpr float kMaxSmoothing = 200.0f;

    friend bool operator==(const BrushPreset&, const BrushPreset&) = default;
};

json::Value toJson(const BrushPreset& preset);
// The preset as a JSON document (json::write of toJson).
std::string writeBrushPreset(const BrushPreset& preset);

// Reads a preset from a parsed document or from JSON text. Fails with `error` on a
// wrong "format" or "version", a member of the wrong type, a number out of its range
// or an invalid curve.
std::optional<BrushPreset> brushPresetFromJson(const json::Value& document, std::string& error);
std::optional<BrushPreset> parseBrushPreset(std::string_view jsonText, std::string& error);

} // namespace cre::sculpt
