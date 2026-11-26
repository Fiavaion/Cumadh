// Alpha images and stamps (MUDBOX_PARITY §5 "Stamps"; ARCHITECTURE §3 stamp(uv)).

#include "sculpt/alpha_image.h"
#include "sculpt/stamp.h"

#include "test_printers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

AlphaImage imageOf(int width, int height, std::vector<uint8_t> bytes) {
    std::string error;
    std::optional<AlphaImage> image = AlphaImage::fromBytes(width, height, bytes, error);
    INFO(error);
    REQUIRE(image);
    return *image;
}

// Two texels, black then white: sampleClamped(u) = 2u - 0.5 for u in [0.25, 0.75], so a
// stamp built on it reads lu back as weight - 0.5 (for |lu| <= 0.5).
AlphaImage horizontalRamp() { return imageOf(2, 1, {0, 255}); }
// Black top row, white bottom row: weight = 0.5 - lv.
AlphaImage verticalRamp() { return imageOf(1, 2, {0, 255}); }

// A dab of radius 2 on the plane z = 0 facing the camera (+z), camera right +x, up +y.
StampDabGeometry facingDab() {
    StampDabGeometry dab;
    dab.centre = Vec3{1.0f, 2.0f, 3.0f};
    dab.radius = 2.0f;
    dab.normal = Vec3{0.0f, 0.0f, 1.0f};
    dab.cameraRight = Vec3{1.0f, 0.0f, 0.0f};
    dab.cameraUp = Vec3{0.0f, 1.0f, 0.0f};
    return dab;
}

StampDabFrame frameFor(const StampOptions& options, const AlphaImage& image, const StampDabGeometry& dab,
                       uint64_t seed = 1) {
    StampRandom random(seed);
    return makeStampDabFrame(options, image, dab, random);
}

} // namespace

// ---- AlphaImage ---------------------------------------------------------------------

TEST_CASE("Alpha image: sizes and samples are validated", "[stamp]") {
    std::string error;
    CHECK_FALSE(AlphaImage::fromBytes(0, 1, {}, error));
    CHECK_THAT(error, ContainsSubstring("1 to 16384"));
    const std::array<uint8_t, 3> three{};
    CHECK_FALSE(AlphaImage::fromBytes(2, 2, three, error));
    CHECK_THAT(error, ContainsSubstring("needs 4 samples, not 3"));
    const std::array<float, 2> bad = {0.5f, 1.5f};
    CHECK_FALSE(AlphaImage::fromFloats(2, 1, bad, error));
    CHECK_THAT(error, ContainsSubstring("sample 1 is not in [0, 1]"));
    const std::array<float, 1> nan = {std::nanf("")};
    CHECK_FALSE(AlphaImage::fromFloats(1, 1, nan, error));
    const std::array<float, 2> good = {0.25f, 1.0f};
    const std::optional<AlphaImage> image = AlphaImage::fromFloats(2, 1, good, error);
    REQUIRE(image);
    CHECK(image->texel(0, 0) == 0.25f);
    CHECK(imageOf(1, 1, {51}).texel(0, 0) == Approx(0.2f));
}

TEST_CASE("Alpha image: bilinear sampling, clamped border", "[stamp]") {
    // 2 x 2: 0, 1 / 0.5, 0 (bytes 0, 255, 127.5 is not a byte: use floats).
    std::string error;
    const std::array<float, 4> samples = {0.0f, 1.0f, 0.5f, 0.0f};
    const AlphaImage image = *AlphaImage::fromFloats(2, 2, samples, error);
    // Texel centres give the texels.
    CHECK(image.sampleClamped({0.25f, 0.25f}) == 0.0f);
    CHECK(image.sampleClamped({0.75f, 0.25f}) == 1.0f);
    CHECK(image.sampleClamped({0.25f, 0.75f}) == 0.5f);
    // Halfway between all four: their mean.
    CHECK(image.sampleClamped({0.5f, 0.5f}) == Approx(0.375f));
    // Between the outermost centres and the edge the edge texel is held.
    CHECK(image.sampleClamped({1.0f, 0.25f}) == 1.0f);
    CHECK(image.sampleClamped({0.0f, 0.0f}) == 0.0f);
    CHECK(image.sampleClamped({0.8f, 0.0f}) == 1.0f);
    // Outside the image: black; NaN counts as outside.
    CHECK(image.sampleClamped({1.01f, 0.25f}) == 0.0f);
    CHECK(image.sampleClamped({0.75f, -0.01f}) == 0.0f);
    CHECK(image.sampleClamped({std::nanf(""), 0.5f}) == 0.0f);
}

TEST_CASE("Alpha image: tiled sampling wraps and blends across the seam", "[stamp]") {
    const AlphaImage ramp = horizontalRamp(); // 0, 1
    // At u = 0 (the seam) the last and the first column are blended half and half.
    CHECK(ramp.sampleTiled({0.0f, 0.5f}) == Approx(0.5f));
    CHECK(ramp.sampleTiled({1.0f, 0.5f}) == Approx(0.5f));
    CHECK(ramp.sampleTiled({0.125f, 0.5f}) == Approx(0.25f)); // a quarter of the way from texel 1 to 0
    // Periodic in both directions, negative coordinates included.
    for (const float u : {0.1f, 0.3f, 0.6f, 0.9f}) {
        CHECK(ramp.sampleTiled({u + 3.0f, 7.5f}) == Approx(ramp.sampleTiled({u, 0.5f})).margin(1e-5));
        CHECK(ramp.sampleTiled({u - 2.0f, -0.5f}) == Approx(ramp.sampleTiled({u, 0.5f})).margin(1e-5));
    }
    CHECK(ramp.sampleTiled({INFINITY, 0.5f}) == 0.0f);
}

// ---- Stamp placement ------------------------------------------------------------------

TEST_CASE("Stamp: at angle 0 on a facing plane u runs along screen right and the top is up", "[stamp]") {
    const StampDabGeometry dab = facingDab();
    const AlphaImage uRamp = horizontalRamp();
    const AlphaImage vRamp = verticalRamp();
    const StampOptions options;
    const StampDabFrame uFrame = frameFor(options, uRamp, dab);
    const StampDabFrame vFrame = frameFor(options, vRamp, dab);

    CHECK(stampWeight(uFrame, dab.centre) == Approx(0.5f));
    // 0.3 of the half side (radius 2 x scale 1) to the right: lu = 0.3.
    CHECK(stampWeight(uFrame, dab.centre + Vec3{0.6f, 0.0f, 0.0f}) == Approx(0.8f));
    CHECK(stampWeight(uFrame, dab.centre + Vec3{-0.6f, 0.0f, 0.0f}) == Approx(0.2f));
    // Up the screen is towards the image's (black) top row.
    CHECK(stampWeight(vFrame, dab.centre + Vec3{0.0f, 0.6f, 0.0f}) == Approx(0.2f));
    CHECK(stampWeight(vFrame, dab.centre + Vec3{0.0f, -0.6f, 0.0f}) == Approx(0.8f));
    // Outside the square: 0.
    CHECK(stampWeight(uFrame, dab.centre + Vec3{2.01f, 0.0f, 0.0f}) == 0.0f);
    CHECK(stampWeight(uFrame, dab.centre + Vec3{1.9f, 1.9f, 0.0f}) == 1.0f); // a corner is inside
}

TEST_CASE("Stamp: UV projection on a tilted plane ignores height along the normal", "[stamp]") {
    StampDabGeometry dab = facingDab();
    dab.normal = normalize(Vec3{1.0f, 2.0f, 3.0f});
    const Vec3 n = dab.normal;
    // The reference tangent is the camera's right axis projected onto the plane.
    const Vec3 t = normalize(dab.cameraRight - n * dot(dab.cameraRight, n));
    const Vec3 b = cross(n, t);
    const AlphaImage uRamp = horizontalRamp();
    const AlphaImage vRamp = verticalRamp();
    const StampDabFrame uFrame = frameFor(StampOptions{}, uRamp, dab);
    const StampDabFrame vFrame = frameFor(StampOptions{}, vRamp, dab);

    const float h = dab.radius;
    for (const float height : {0.0f, 0.7f, -1.3f}) {
        INFO("height " << height);
        const Vec3 p = dab.centre + t * (0.25f * h) + b * (-0.4f * h) + n * height;
        CHECK(stampWeight(uFrame, p) == Approx(0.5f + 0.25f).margin(1e-5));
        CHECK(stampWeight(vFrame, p) == Approx(0.5f + 0.4f).margin(1e-5));
    }
    // The u axis still leans to screen right.
    CHECK(dot(uFrame.axisU, dab.cameraRight) > 0.0f);
}

TEST_CASE("Stamp: a plane facing sideways takes its axes from the camera's up", "[stamp]") {
    StampDabGeometry dab = facingDab();
    dab.normal = Vec3{1.0f, 0.0f, 0.0f}; // along the camera's right axis
    const AlphaImage vRamp = verticalRamp();
    const StampDabFrame frame = frameFor(StampOptions{}, vRamp, dab);
    CHECK(stampWeight(frame, dab.centre + Vec3{0.0f, 0.6f, 0.0f}) == Approx(0.2f)); // up is still the top
    CHECK(std::isfinite(frame.axisU.x));
    CHECK(length(frame.axisU) == Approx(0.5f)); // 1 / half side
}

TEST_CASE("Stamp: a fixed angle turns the stamp counter-clockwise about the normal", "[stamp]") {
    const StampDabGeometry dab = facingDab();
    const AlphaImage uRamp = horizontalRamp();
    StampOptions options;
    options.angle = 90.0f;
    const StampDabFrame frame = frameFor(options, uRamp, dab);
    // +u now points up the screen (+y).
    CHECK(stampWeight(frame, dab.centre + Vec3{0.0f, 0.6f, 0.0f}) == Approx(0.8f).margin(1e-5));
    CHECK(stampWeight(frame, dab.centre + Vec3{0.6f, 0.0f, 0.0f}) == Approx(0.5f).margin(1e-5));
}

TEST_CASE("Stamp: follow stroke aligns u with the stroke direction", "[stamp]") {
    StampDabGeometry dab = facingDab();
    dab.strokeDirection = normalize(Vec3{-1.0f, 1.0f, 0.0f});
    const AlphaImage uRamp = horizontalRamp();
    StampOptions options;
    options.rotation = StampRotation::FollowStroke;
    const StampDabFrame frame = frameFor(options, uRamp, dab);
    CHECK(stampWeight(frame, dab.centre + dab.strokeDirection * 0.6f) == Approx(0.8f).margin(1e-5));

    // An angle is added to the stroke direction.
    options.angle = -90.0f;
    const StampDabFrame turned = frameFor(options, uRamp, dab);
    const Vec3 right = cross(dab.strokeDirection, dab.normal); // clockwise from the stroke
    CHECK(stampWeight(turned, dab.centre + right * 0.6f) == Approx(0.8f).margin(1e-5));

    // A dab that did not move falls back to the camera's right axis.
    dab.strokeDirection = Vec3{};
    options.angle = 0.0f;
    const StampDabFrame still = frameFor(options, uRamp, dab);
    CHECK(stampWeight(still, dab.centre + Vec3{0.6f, 0.0f, 0.0f}) == Approx(0.8f).margin(1e-5));
}

TEST_CASE("Stamp: scale, invert and fade", "[stamp]") {
    const StampDabGeometry dab = facingDab();
    const AlphaImage uRamp = horizontalRamp();
    StampOptions options;
    options.scale = 2.0f; // half side 4
    CHECK(stampWeight(frameFor(options, uRamp, dab), dab.centre + Vec3{0.6f, 0.0f, 0.0f}) ==
          Approx(0.65f).margin(1e-5));

    options = StampOptions{};
    options.invert = true;
    const StampDabFrame inverted = frameFor(options, uRamp, dab);
    CHECK(stampWeight(inverted, dab.centre + Vec3{0.6f, 0.0f, 0.0f}) == Approx(0.2f).margin(1e-5));
    CHECK(stampWeight(inverted, dab.centre + Vec3{5.0f, 0.0f, 0.0f}) == 1.0f); // outside: 1 - 0

    const AlphaImage white; // 1 everywhere inside the square
    options = StampOptions{};
    options.fade = 0.5f;
    const StampDabFrame faded = frameFor(options, white, dab);
    CHECK(stampWeight(faded, dab.centre) == 1.0f);
    CHECK(stampWeight(faded, dab.centre + Vec3{0.9f, 0.0f, 0.0f}) == 1.0f); // 0.55 from the border
    // 0.25 of the half side from the border: halfway through the fade band.
    CHECK(stampWeight(faded, dab.centre + Vec3{1.5f, 0.0f, 0.0f}) == Approx(0.5f).margin(1e-5));
    CHECK(stampWeight(faded, dab.centre + Vec3{1.99f, 0.0f, 0.0f}) < 0.01f);
    CHECK(stampWeight(frameFor(StampOptions{}, white, dab), dab.centre + Vec3{1.99f, 0.0f, 0.0f}) == 1.0f);
}

// ---- Randomness -------------------------------------------------------------------------

TEST_CASE("Stamp random: the same seed gives the same sequence", "[stamp]") {
    StampRandom a(42);
    StampRandom b(42);
    StampRandom c(43);
    bool differs = false;
    for (int i = 0; i < 100; ++i) {
        const float x = a.next();
        CHECK(x == b.next());
        CHECK((x >= 0.0f && x < 1.0f));
        differs = differs || x != c.next();
    }
    CHECK(differs);
    // The first value is pinned, so a change of generator is noticed (golden replays).
    CHECK(StampRandom(0).next() == Approx(0.8833f).margin(1e-4));
}

TEST_CASE("Stamp random: jitter stays in range and is reproducible per stroke", "[stamp]") {
    const StampDabGeometry dab = facingDab();
    const AlphaImage white;
    StampOptions options;
    options.randomRotation = 30.0f;
    options.randomScale = 0.5f;
    options.randomStrength = 0.4f;
    options.randomFlip = true;

    StampRandom first(7);
    StampRandom second(7);
    int flipped = 0;
    float lowestStrength = 1.0f;
    for (int i = 0; i < 400; ++i) {
        const StampDabFrame a = makeStampDabFrame(options, white, dab, first);
        const StampDabFrame b = makeStampDabFrame(options, white, dab, second);
        CHECK(a.axisU == b.axisU);
        CHECK(a.axisV == b.axisV);
        CHECK(a.strength == b.strength);
        CHECK((a.strength >= 0.6f && a.strength <= 1.0f));
        lowestStrength = std::min(lowestStrength, a.strength);
        // Half side in [1, 3] (radius 2, scale factor in [0.5, 1.5]).
        const float halfSide = 1.0f / length(a.axisV);
        CHECK((halfSide >= 0.999f && halfSide <= 3.001f));
        // Rotation within +-30 degrees of screen right: b's angle from +y.
        const float degrees = std::atan2(-a.axisV.x, a.axisV.y) * 180.0f / 3.14159265f;
        CHECK(std::fabs(degrees) <= 30.001f);
        // Flipped: u runs against the turned v axis's right-hand side.
        if (dot(cross(a.axisU, a.axisV), dab.normal) < 0.0f) {
            ++flipped;
        }
    }
    CHECK((flipped > 150 && flipped < 250));
    CHECK(lowestStrength < 0.65f);
}

TEST_CASE("Stamp random: every dab draws four numbers whatever the options", "[stamp]") {
    // Turning flip and rotation jitter on must not change the strength jitter.
    const StampDabGeometry dab = facingDab();
    const AlphaImage white;
    StampOptions plain;
    plain.randomStrength = 0.5f;
    StampOptions busy = plain;
    busy.randomFlip = true;
    busy.randomRotation = 45.0f;
    busy.randomScale = 0.3f;
    StampRandom a(99);
    StampRandom b(99);
    for (int i = 0; i < 50; ++i) {
        CHECK(makeStampDabFrame(plain, white, dab, a).strength ==
              makeStampDabFrame(busy, white, dab, b).strength);
    }
}

TEST_CASE("Stamp: random rotation mode spreads the angle over the full turn", "[stamp]") {
    const StampDabGeometry dab = facingDab();
    const AlphaImage white;
    StampOptions options;
    options.rotation = StampRotation::Random;
    StampRandom random(5);
    std::array<int, 4> quadrants{};
    for (int i = 0; i < 200; ++i) {
        const StampDabFrame frame = makeStampDabFrame(options, white, dab, random);
        const float radians = std::atan2(frame.axisU.y, frame.axisU.x); // (-pi, pi]
        const int quadrant = std::clamp(static_cast<int>((radians + 3.14159265f) / 1.5707963f), 0, 3);
        ++quadrants[static_cast<std::size_t>(quadrant)];
    }
    for (const int count : quadrants) {
        CHECK(count > 25);
    }
}

TEST_CASE("Stamp: the weight stays in [0, 1]", "[stamp]") {
    const StampDabGeometry dab = facingDab();
    const AlphaImage uRamp = horizontalRamp();
    StampOptions options;
    options.randomStrength = 1.0f;
    options.fade = 0.3f;
    options.invert = true;
    StampRandom random(3);
    for (int i = 0; i < 20; ++i) {
        const StampDabFrame frame = makeStampDabFrame(options, uRamp, dab, random);
        for (float x = -3.0f; x <= 3.0f; x += 0.37f) {
            for (float y = -3.0f; y <= 3.0f; y += 0.41f) {
                const float w = stampWeight(frame, dab.centre + Vec3{x, y, 0.2f});
                CHECK((w >= 0.0f && w <= 1.0f));
            }
        }
    }
}

// ---- JSON --------------------------------------------------------------------------------

TEST_CASE("Stamp options JSON: round-trip and rejections", "[stamp][json]") {
    StampOptions edited;
    edited.enabled = true;
    edited.image = "Skin Pores";
    edited.rotation = StampRotation::FollowStroke;
    edited.angle = -12.5f;
    edited.scale = 1.7f;
    edited.randomRotation = 33.0f;
    edited.randomScale = 0.25f;
    edited.randomStrength = 0.6f;
    edited.randomFlip = true;
    edited.invert = true;
    edited.fade = 0.2f;
    edited.overrideSpacing = true;
    edited.spacing = 0.8f;

    std::string error;
    for (const StampOptions& options : {StampOptions{}, edited}) {
        StampOptions back;
        back.scale = 3.0f; // overwritten by the document
        REQUIRE(readStampOptions(toJson(options), back, error));
        CHECK(back == options);
    }

    const auto rejection = [](std::string_view text) {
        std::string message;
        StampOptions options;
        CHECK_FALSE(readStampOptions(*json::parse(text, message), options, message));
        return message;
    };
    CHECK_THAT(rejection(R"({"rotation": "spin"})"), ContainsSubstring("\"rotation\" must be"));
    CHECK_THAT(rejection(R"({"scale": 0})"), ContainsSubstring("\"scale\" must be above 0"));
    CHECK_THAT(rejection(R"({"randomScale": 0.95})"), ContainsSubstring("\"randomScale\""));
    CHECK_THAT(rejection(R"({"fade": 1.5})"), ContainsSubstring("\"fade\""));
    CHECK_THAT(rejection(R"({"image": 3})"), ContainsSubstring("\"image\" must be a string"));
    CHECK_THAT(rejection(R"({"spacing": 0})"), ContainsSubstring("\"spacing\""));
    CHECK_THAT(rejection("[]"), ContainsSubstring("must be an object"));
}
