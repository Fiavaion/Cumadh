// Falloff curves and their LUT (ARCHITECTURE Â§5, MUDBOX_PARITY Â§4).

#include "sculpt/falloff_curve.h"

#include "test_printers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <limits>
#include <set>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using Catch::Matchers::ContainsSubstring;

namespace {

constexpr int kProbes = 10000; // x = i / kProbes, i = 0..kProbes

float probe(int i) { return static_cast<float>(i) / static_cast<float>(kProbes); }

FalloffCurve curveOf(std::vector<Vec2> points) {
    std::string error;
    std::optional<FalloffCurve> curve = FalloffCurve::fromPoints(points, error);
    INFO(error);
    REQUIRE(curve);
    return *curve;
}

std::string rejection(std::vector<Vec2> points) {
    std::string error;
    CHECK_FALSE(FalloffCurve::fromPoints(points, error));
    return error;
}

std::string jsonRejection(std::string_view text) {
    std::string error;
    const std::optional<json::Value> value = json::parse(text, error);
    REQUIRE(value);
    CHECK_FALSE(falloffCurveFromJson(*value, error));
    return error;
}

} // namespace

TEST_CASE("Falloff presets: twelve shapes, smooth first", "[falloff]") {
    const std::vector<FalloffPreset>& presets = falloffPresets();
    REQUIRE(presets.size() == 12); // MUDBOX_PARITY Â§4
    CHECK(presets.front().id == "smooth");
    CHECK(defaultFalloff() == presets.front().curve);

    std::set<std::string_view> ids;
    for (const FalloffPreset& preset : presets) {
        CHECK(ids.insert(preset.id).second);
        CHECK(findFalloffPreset(preset.id) == &preset);
        CHECK(preset.curve.points().size() <= FalloffCurve::kMaxPoints);
    }
    CHECK(findFalloffPreset("nope") == nullptr);

    // The shapes the names promise.
    CHECK(findFalloffPreset("linear")->curve.evaluate(0.25f) == Catch::Approx(0.75f));
    CHECK(findFalloffPreset("flat")->curve.evaluate(0.9f) == 1.0f);
    CHECK(findFalloffPreset("hard")->curve.evaluate(0.8f) == 1.0f);
    CHECK(findFalloffPreset("ring")->curve.evaluate(0.0f) == 0.0f);
    CHECK(findFalloffPreset("ring")->curve.evaluate(0.5f) == 1.0f);
    CHECK(findFalloffPreset("sharp")->curve.evaluate(0.5f) < 0.2f);
    CHECK(findFalloffPreset("soft")->curve.evaluate(0.5f) > 0.7f);
}

TEST_CASE("Falloff LUT: samples are the curve, lookups stay within 2e-3 of it", "[falloff]") {
    for (const FalloffPreset& preset : falloffPresets()) {
        INFO(preset.id);
        const FalloffLut lut(preset.curve);
        for (std::size_t i = 0; i < FalloffLut::kSize; ++i) {
            const float x = static_cast<float>(i) / 255.0f;
            CHECK(lut.sample(x) == preset.curve.evaluate(x));
        }
        float worst = 0.0f;
        for (int i = 0; i <= kProbes; ++i) {
            worst = std::max(worst, std::fabs(lut.sample(probe(i)) - preset.curve.evaluate(probe(i))));
        }
        INFO("largest LUT error " << worst);
        CHECK(worst <= 2e-3f);
    }
}

TEST_CASE("Falloff presets marked non-increasing stay so, as spline and as LUT", "[falloff]") {
    int checked = 0;
    for (const FalloffPreset& preset : falloffPresets()) {
        if (!preset.nonIncreasing) {
            continue;
        }
        ++checked;
        INFO(preset.id);
        const FalloffLut lut(preset.curve);
        float previousCurve = preset.curve.evaluate(0.0f);
        float previousLut = lut.sample(0.0f);
        for (int i = 1; i <= kProbes; ++i) {
            const float curve = preset.curve.evaluate(probe(i));
            const float sampled = lut.sample(probe(i));
            INFO("x = " << probe(i));
            REQUIRE(curve <= previousCurve);
            REQUIRE(sampled <= previousLut);
            previousCurve = curve;
            previousLut = sampled;
        }
    }
    CHECK(checked == 9);
}

TEST_CASE("Falloff curve: passes through its points; ends and out-of-range x clamp", "[falloff]") {
    const FalloffCurve curve = curveOf({{0.0f, 0.9f}, {0.3f, 0.6f}, {0.7f, 0.2f}, {1.0f, 0.1f}});
    for (const Vec2 point : curve.points()) {
        CHECK(curve.evaluate(point.x) == Catch::Approx(point.y).margin(1e-6));
    }
    CHECK(curve.evaluate(0.0f) == 0.9f);
    CHECK(curve.evaluate(1.0f) == Catch::Approx(0.1f).margin(1e-6));
    CHECK(curve.evaluate(-3.0f) == curve.evaluate(0.0f));
    CHECK(curve.evaluate(7.0f) == curve.evaluate(1.0f));
    CHECK(curve.evaluate(std::numeric_limits<float>::quiet_NaN()) == curve.evaluate(1.0f));
    CHECK(curve.evaluate(std::numeric_limits<float>::infinity()) == curve.evaluate(1.0f));

    const FalloffLut lut(curve);
    CHECK(lut.sample(-1.0f) == lut.values.front());
    CHECK(lut.sample(2.0f) == lut.values.back());
    CHECK(lut.sample(std::numeric_limits<float>::quiet_NaN()) == lut.values.back());

    // End slopes are the end segments' slopes, so two points are a straight line and
    // evenly spaced points on a line stay on it (Catmull-Rom reproduces linear data).
    const FalloffCurve two = curveOf({{0.0f, 0.2f}, {1.0f, 0.8f}});
    const FalloffCurve three = curveOf({{0.0f, 0.0f}, {0.5f, 0.5f}, {1.0f, 1.0f}});
    // Slopes use the real x spacing, so unevenly spaced points on a line stay on it too.
    const FalloffCurve uneven = curveOf({{0.0f, 0.0f}, {0.2f, 0.2f}, {0.9f, 0.9f}, {1.0f, 1.0f}});
    for (int i = 0; i <= 100; ++i) {
        const float x = static_cast<float>(i) / 100.0f;
        CHECK(two.evaluate(x) == Catch::Approx(0.2f + 0.6f * x).margin(1e-6));
        CHECK(three.evaluate(x) == Catch::Approx(x).margin(1e-6));
        CHECK(uneven.evaluate(x) == Catch::Approx(x).margin(1e-6));
    }
}

TEST_CASE("Falloff curve: spline overshoot is clamped to [0, 1]", "[falloff]") {
    // Between (0.5, 1) and (0.6, 1) the Catmull-Rom slopes are +1.67 and -2, so the
    // unclamped cubic rises above 1 there (and dips below 0 on the way down).
    const FalloffCurve curve = curveOf({{0.0f, 0.0f}, {0.5f, 1.0f}, {0.6f, 1.0f}, {1.0f, 0.0f}});
    bool reachedOne = false;
    for (int i = 0; i <= kProbes; ++i) {
        const float y = curve.evaluate(probe(i));
        REQUIRE(y >= 0.0f);
        REQUIRE(y <= 1.0f);
        reachedOne = reachedOne || (probe(i) > 0.5f && probe(i) < 0.6f && y == 1.0f);
    }
    CHECK(reachedOne);
}

TEST_CASE("Falloff curve: invalid control points are rejected", "[falloff]") {
    CHECK_THAT(rejection({{0.0f, 1.0f}}), ContainsSubstring("2 to 8 points"));
    CHECK_THAT(rejection({{0.0f, 1.0f},
                          {0.1f, 1.0f},
                          {0.2f, 1.0f},
                          {0.3f, 1.0f},
                          {0.4f, 1.0f},
                          {0.5f, 1.0f},
                          {0.6f, 1.0f},
                          {0.7f, 1.0f},
                          {1.0f, 1.0f}}),
               ContainsSubstring("not 9"));
    CHECK_THAT(rejection({{0.0f, 1.0f}, {0.5f, 0.5f}, {0.4f, 0.4f}, {1.0f, 0.0f}}),
               ContainsSubstring("point 3: x must be greater"));
    CHECK_THAT(rejection({{0.0f, 1.0f}, {0.5f, 0.5f}, {0.5f, 0.4f}, {1.0f, 0.0f}}),
               ContainsSubstring("point 3: x must be greater"));
    CHECK_THAT(rejection({{0.1f, 1.0f}, {1.0f, 0.0f}}), ContainsSubstring("first point must be at x = 0"));
    CHECK_THAT(rejection({{0.0f, 1.0f}, {0.9f, 0.0f}}), ContainsSubstring("last at x = 1"));
    CHECK_THAT(rejection({{0.0f, 1.5f}, {1.0f, 0.0f}}), ContainsSubstring("point 1: x and y must be"));
    CHECK_THAT(rejection({{0.0f, 1.0f}, {1.0f, -0.1f}}), ContainsSubstring("point 2: x and y must be"));
    CHECK_THAT(rejection({{0.0f, std::numeric_limits<float>::quiet_NaN()}, {1.0f, 0.0f}}),
               ContainsSubstring("point 1"));
}

TEST_CASE("Falloff curve JSON: every preset round-trips exactly and reads cleanly", "[falloff][json]") {
    for (const FalloffPreset& preset : falloffPresets()) {
        INFO(preset.id);
        const std::string text = json::write(toJson(preset.curve));
        std::string error;
        const std::optional<json::Value> value = json::parse(text, error);
        REQUIRE(value);
        const std::optional<FalloffCurve> back = falloffCurveFromJson(*value, error);
        INFO(error);
        REQUIRE(back);
        CHECK(*back == preset.curve);
    }
    // Floats are written as their shortest decimal, not the double's expansion.
    const std::string smooth = json::write(toJson(defaultFalloff()));
    CHECK_THAT(smooth, ContainsSubstring("0.9045\n"));
    CHECK_THAT(smooth, !ContainsSubstring("0.90450"));
}

TEST_CASE("Falloff curve JSON: malformed curves are rejected with a reason", "[falloff][json]") {
    CHECK_THAT(jsonRejection(R"({"points": []})"), ContainsSubstring("must be an array"));
    CHECK_THAT(jsonRejection(R"([[0, 1], [1]])"), ContainsSubstring("point 2: expected [x, y]"));
    CHECK_THAT(jsonRejection(R"([[0, 1], [1, 0, 0]])"), ContainsSubstring("point 2: expected [x, y]"));
    CHECK_THAT(jsonRejection(R"([[0, 1], ["1", 0]])"), ContainsSubstring("point 2: expected [x, y]"));
    CHECK_THAT(jsonRejection(R"([[0, 1], {"x": 1, "y": 0}])"), ContainsSubstring("point 2: expected [x, y]"));
    CHECK_THAT(jsonRejection(R"([[0, 1]])"), ContainsSubstring("2 to 8 points"));
    CHECK_THAT(jsonRejection(R"([[0, 1], [0.6, 0.5], [0.5, 0.2], [1, 0]])"),
               ContainsSubstring("x must be greater"));
    CHECK_THAT(jsonRejection(R"([[0, 1], [1, 2]])"), ContainsSubstring("from 0 to 1"));
}
