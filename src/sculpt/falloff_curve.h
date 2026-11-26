#pragma once

// Falloff curves (ARCHITECTURE §5, MUDBOX_PARITY §4) and the pressure mapping curves
// that use the same type (MUDBOX_PARITY §3 "Strength on Pressure, Size on Pressure").
//
// A curve is 2 to 8 control points (x, y) in [0,1] x [0,1]. For a falloff, x is the
// normalised distance from the brush centre (0 centre, 1 edge) and y the weight; for a
// pressure mapping, x is the pen pressure and y the factor applied to size or strength.
//
// Evaluation is a Catmull-Rom spline through the points, written as y = f(x) so that
// every x has exactly one weight (a parametric Catmull-Rom through (x, y) points can
// loop back in x):
//   - on the segment [x_i, x_i+1] the curve is the cubic Hermite polynomial through
//     (x_i, y_i) and (x_i+1, y_i+1) with slopes m_i and m_i+1;
//   - an interior point's slope is the Catmull-Rom one, the slope of the chord between
//     its neighbours: m_i = (y_i+1 - y_i-1) / (x_i+1 - x_i-1);
//   - an end point's slope is the slope of its one segment (the usual "phantom point"
//     P_-1 = 2 P_0 - P_1). Two points therefore give a straight line;
//   - the spline can overshoot between points whose slopes disagree, so the result is
//     clamped to [0,1]; x outside [0,1] is clamped too, and NaN counts as 1 (outside
//     the brush).
//
// The sculpt worker does not evaluate the spline per vertex: it bakes it once per stroke
// into a FalloffLut (256 samples, linearly interpolated lookup).

#include "core/json/json.h"
#include "core/math/vec.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cumadh::sculpt {

class FalloffCurve {
  public:
    static constexpr std::size_t kMaxPoints = 8; // MUDBOX_PARITY §4 "Up to 8 points"

    // The default curve is the straight line from (0, 1) to (1, 0).
    FalloffCurve() = default;

    // A curve through `points`, or nothing (with `error` set) unless: there are 2 to
    // kMaxPoints points, every coordinate is finite and in [0,1], x strictly increases,
    // the first x is 0 and the last x is 1 (the editor keeps the end points on the
    // borders and only moves them vertically).
    static std::optional<FalloffCurve> fromPoints(std::span<const Vec2> points, std::string& error);

    std::span<const Vec2> points() const { return {m_points.data(), m_count}; }

    // The spline at x, as described at the top of this file. Always in [0,1].
    float evaluate(float x) const;

    friend bool operator==(const FalloffCurve& a, const FalloffCurve& b) {
        return a.m_count == b.m_count &&
               std::equal(a.m_points.begin(), a.m_points.begin() + a.m_count, b.m_points.begin());
    }

  private:
    std::array<Vec2, kMaxPoints> m_points = {Vec2{0.0f, 1.0f}, Vec2{1.0f, 0.0f}};
    std::size_t m_count = 2;
};

// A curve baked into 256 evenly spaced samples: values[i] = curve.evaluate(i / 255).
struct FalloffLut {
    static constexpr std::size_t kSize = 256;
    std::array<float, kSize> values{};

    explicit FalloffLut(const FalloffCurve& curve);

    // Linear interpolation between the two nearest samples; x is clamped to [0,1] and
    // NaN counts as 1, as in FalloffCurve::evaluate.
    float sample(float x) const;
};

// ---- Presets ----------------------------------------------------------------

// MUDBOX_PARITY §4: the Falloff panel offers 12 preset shapes. These are recreated from
// the described shapes (linear, smooth, sharp, hard-edged, ring, ...); names and exact
// control points are Cumadh's own.
struct FalloffPreset {
    std::string_view id;   // stable, stored in files ("smooth")
    std::string_view name; // shown in the UI
    FalloffCurve curve;
    // True if the weight never rises from centre to edge; the tests hold every such
    // preset to it, after the spline and the LUT.
    bool nonIncreasing = true;
};

const std::vector<FalloffPreset>& falloffPresets(); // 12 presets, "smooth" first
const FalloffPreset* findFalloffPreset(std::string_view id);

// The default falloff of a new brush: the "smooth" preset.
FalloffCurve defaultFalloff();
// The default pressure mapping: factor = pressure, the line from (0, 0) to (1, 1).
FalloffCurve linearPressureCurve();

// ---- JSON -------------------------------------------------------------------

// A curve is written as an array of [x, y] pairs: [[0, 1], [0.5, 0.5], [1, 0]].
json::Value toJson(const FalloffCurve& curve);
// Reads that form; fails with `error` on anything fromPoints() rejects, or on a value
// that is not an array of two-number arrays.
std::optional<FalloffCurve> falloffCurveFromJson(const json::Value& value, std::string& error);

} // namespace cumadh::sculpt
