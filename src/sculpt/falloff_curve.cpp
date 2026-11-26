#include "sculpt/falloff_curve.h"

#include "sculpt/json_number.h"

#include <cmath>
#include <cstdlib>
#include <initializer_list>

namespace cumadh::sculpt {
namespace {

// x clamped to [0,1], with NaN treated as 1 (outside the brush).
float clampUnit(float x) {
    if (std::isnan(x)) {
        return 1.0f;
    }
    return std::clamp(x, 0.0f, 1.0f);
}

bool inUnitRange(float v) { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; }

// The slope of the spline at point i (see the header): the chord between the
// neighbours for an interior point, the one segment's slope at an end.
float slopeAt(std::span<const Vec2> p, std::size_t i) {
    const std::size_t before = i == 0 ? 0 : i - 1;
    const std::size_t after = i + 1 == p.size() ? i : i + 1;
    return (p[after].y - p[before].y) / (p[after].x - p[before].x);
}

FalloffCurve curveOf(std::initializer_list<Vec2> points) {
    std::string error;
    std::optional<FalloffCurve> curve = FalloffCurve::fromPoints(points, error);
    if (!curve) {
        std::abort(); // a preset that does not validate is a build defect; the tests catch it
    }
    return *curve;
}

std::vector<FalloffPreset> makePresets() {
    // MUDBOX_PARITY §4: twelve shapes. Control points are chosen by eye from the shape
    // each describes (many are samples of a simple formula, noted alongside).
    return {
        // The default: a bell, sampled from 0.5 (1 + cos(pi x)).
        {"smooth", "Smooth",
         curveOf({{0.0f, 1.0f},
                  {0.2f, 0.9045f},
                  {0.4f, 0.6545f},
                  {0.6f, 0.3455f},
                  {0.8f, 0.0955f},
                  {1.0f, 0.0f}})},
        // A cone.
        {"linear", "Linear", curveOf({{0.0f, 1.0f}, {1.0f, 0.0f}})},
        // A wide, soft dome: 1 - x^2.
        {"soft", "Soft",
         curveOf({{0.0f, 1.0f}, {0.25f, 0.9375f}, {0.5f, 0.75f}, {0.75f, 0.4375f}, {1.0f, 0.0f}})},
        // A hemisphere's profile: sqrt(1 - x^2).
        {"dome", "Dome",
         curveOf({{0.0f, 1.0f}, {0.4f, 0.9165f}, {0.7f, 0.7141f}, {0.9f, 0.4359f}, {1.0f, 0.0f}})},
        // A sharp point: (1 - x)^3.
        // (Samples at x = 0.25, 0.5, 0.75 put a flat spot near x = 0.91 where float
        // rounding rose by 1e-9; these do not.)
        {"sharp", "Sharp",
         curveOf({{0.0f, 1.0f}, {0.2f, 0.512f}, {0.45f, 0.1664f}, {0.7f, 0.027f}, {1.0f, 0.0f}})},
        // Sharper still: most of the weight within the inner tenth.
        {"needle", "Needle",
         curveOf({{0.0f, 1.0f}, {0.08f, 0.4f}, {0.25f, 0.1f}, {0.6f, 0.02f}, {1.0f, 0.0f}})},
        // Full weight over most of the brush, then a short soft edge.
        {"plateau", "Plateau", curveOf({{0.0f, 1.0f}, {0.7f, 1.0f}, {0.9f, 0.2f}, {1.0f, 0.0f}})},
        // Full weight almost to the rim: a hard-edged disc.
        {"hard", "Hard Edge", curveOf({{0.0f, 1.0f}, {0.85f, 1.0f}, {0.95f, 0.1f}, {1.0f, 0.0f}})},
        // No falloff at all.
        {"flat", "Flat", curveOf({{0.0f, 1.0f}, {1.0f, 1.0f}})},
        // Two levels: a raised centre on a lower shelf. Catmull-Rom does not preserve
        // monotonicity, so the shelf ripples (by under 1e-5, invisible) and the preset
        // is not marked non-increasing.
        {"terrace", "Terrace",
         curveOf({{0.0f, 1.0f}, {0.3f, 1.0f}, {0.45f, 0.5f}, {0.65f, 0.5f}, {0.8f, 0.0f}, {1.0f, 0.0f}}),
         false},
        // A ring: nothing at the centre, full weight halfway out.
        {"ring", "Ring", curveOf({{0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f}}), false},
        // A crater rim: little weight inside, a sharp ridge near the edge.
        {"rim", "Rim", curveOf({{0.0f, 0.2f}, {0.6f, 0.3f}, {0.85f, 1.0f}, {1.0f, 0.0f}}), false},
    };
}

} // namespace

std::optional<FalloffCurve> FalloffCurve::fromPoints(std::span<const Vec2> points, std::string& error) {
    if (points.size() < 2 || points.size() > kMaxPoints) {
        error = "a curve needs 2 to " + std::to_string(kMaxPoints) + " points, not " +
                std::to_string(points.size());
        return std::nullopt;
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const std::string where = "point " + std::to_string(i + 1) + ": ";
        if (!inUnitRange(points[i].x) || !inUnitRange(points[i].y)) {
            error = where + "x and y must be numbers from 0 to 1";
            return std::nullopt;
        }
        if (i > 0 && !(points[i].x > points[i - 1].x)) {
            error = where + "x must be greater than the previous point's";
            return std::nullopt;
        }
    }
    if (points.front().x != 0.0f || points.back().x != 1.0f) {
        error = "the first point must be at x = 0 and the last at x = 1";
        return std::nullopt;
    }
    FalloffCurve curve;
    std::copy(points.begin(), points.end(), curve.m_points.begin());
    curve.m_count = points.size();
    return curve;
}

float FalloffCurve::evaluate(float x) const {
    const std::span<const Vec2> p = points();
    x = clampUnit(x);

    // The segment [p[i], p[i + 1]] that holds x. x == 1 lands in the last segment.
    std::size_t i = 0;
    while (i + 2 < p.size() && x > p[i + 1].x) {
        ++i;
    }
    const float width = p[i + 1].x - p[i].x;
    const float t = (x - p[i].x) / width;
    const float t2 = t * t;
    const float t3 = t2 * t;

    // Cubic Hermite basis functions.
    const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
    const float h10 = t3 - 2.0f * t2 + t;
    const float h01 = -2.0f * t3 + 3.0f * t2;
    const float h11 = t3 - t2;

    const float y =
        h00 * p[i].y + h10 * width * slopeAt(p, i) + h01 * p[i + 1].y + h11 * width * slopeAt(p, i + 1);
    return std::clamp(y, 0.0f, 1.0f);
}

FalloffLut::FalloffLut(const FalloffCurve& curve) {
    for (std::size_t i = 0; i < kSize; ++i) {
        values[i] = curve.evaluate(static_cast<float>(i) / static_cast<float>(kSize - 1));
    }
}

float FalloffLut::sample(float x) const {
    const float position = clampUnit(x) * static_cast<float>(kSize - 1);
    const std::size_t i = std::min(static_cast<std::size_t>(position), kSize - 2);
    const float fraction = position - static_cast<float>(i);
    return values[i] + (values[i + 1] - values[i]) * fraction;
}

const std::vector<FalloffPreset>& falloffPresets() {
    static const std::vector<FalloffPreset> presets = makePresets();
    return presets;
}

const FalloffPreset* findFalloffPreset(std::string_view id) {
    for (const FalloffPreset& preset : falloffPresets()) {
        if (preset.id == id) {
            return &preset;
        }
    }
    return nullptr;
}

FalloffCurve defaultFalloff() { return falloffPresets().front().curve; }

FalloffCurve linearPressureCurve() { return curveOf({{0.0f, 0.0f}, {1.0f, 1.0f}}); }

json::Value toJson(const FalloffCurve& curve) {
    json::Array points;
    for (const Vec2 point : curve.points()) {
        points.push_back(json::Array{shortestDecimal(point.x), shortestDecimal(point.y)});
    }
    return points;
}

std::optional<FalloffCurve> falloffCurveFromJson(const json::Value& value, std::string& error) {
    if (!value.isArray()) {
        error = "a curve must be an array of [x, y] points";
        return std::nullopt;
    }
    std::vector<Vec2> points;
    for (const json::Value& entry : value.asArray()) {
        if (!entry.isArray() || entry.asArray().size() != 2 || !entry.asArray()[0].isNumber() ||
            !entry.asArray()[1].isNumber()) {
            error = "point " + std::to_string(points.size() + 1) + ": expected [x, y]";
            return std::nullopt;
        }
        points.push_back({static_cast<float>(entry.asArray()[0].asNumber()),
                          static_cast<float>(entry.asArray()[1].asNumber())});
    }
    return FalloffCurve::fromPoints(points, error);
}

} // namespace cumadh::sculpt
