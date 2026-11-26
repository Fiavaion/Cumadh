// Golden data for stamps (PRD §7): a fixed stamp image on a fixed dab frame, sampled
// on a grid of points across and around the dab, gives the weight grid stored in
// tests/golden/stamp_weights.json.
//
// Everything that decides the weights is exercised at once: a tilted surface, follow-
// stroke orientation plus an angle, rotation / scale / strength jitter and a flip from
// the seeded generator (the third dab of the stroke), scale, edge fade, heights off the
// tangent plane, and bilinear sampling of an asymmetric image. The inputs are defined
// here; the fixture holds only the weights. It is rewritten only by
// `python tools/regen_golden.py stamp`, which runs the hidden test "[regen-golden-stamp]";
// review the diff before committing.
//
// The frame goes through std::cos / std::sin, which the C libraries do not round
// identically, so weights are compared within kTolerance rather than bit for bit.

#include "sculpt/stamp.h"

#include "core/json/json.h"

#include <catch2/catch_test_macros.hpp>

#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;

namespace {

constexpr std::string_view kFormat = "cumadh-golden-stamp";
constexpr int kGrid = 21;        // kGrid x kGrid points
constexpr float kExtent = 1.25f; // the grid spans +-kExtent dab radii
constexpr float kTolerance = 2e-5f;

std::filesystem::path fixturePath() {
    return std::filesystem::path(CUMADH_GOLDEN_DIR) / "stamp_weights.json";
}

// 32 x 32: a ramp to the right plus a bowl downwards, with a black notch in the top-left
// corner, so any mirror or turn of the mapping changes the grid.
AlphaImage goldenImage() {
    constexpr int kSide = 32;
    std::vector<float> samples;
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            const float fx = static_cast<float>(x) / (kSide - 1);
            const float fy = static_cast<float>(y) / (kSide - 1);
            const bool notch = x < 10 && y < 8;
            samples.push_back(notch ? 0.0f : 0.6f * fx + 0.4f * fy * fy);
        }
    }
    std::string error;
    return *AlphaImage::fromFloats(kSide, kSide, samples, error);
}

std::vector<float> computeWeights() {
    const AlphaImage image = goldenImage();
    StampOptions options;
    options.enabled = true;
    options.rotation = StampRotation::FollowStroke;
    options.angle = 20.0f;
    options.scale = 0.9f;
    options.randomRotation = 15.0f;
    options.randomScale = 0.2f;
    options.randomStrength = 0.3f;
    options.randomFlip = true;
    options.fade = 0.25f;

    StampDabGeometry dab;
    dab.centre = Vec3{0.25f, -0.5f, 1.0f};
    dab.radius = 0.4f;
    dab.normal = normalize(Vec3{0.3f, -0.4f, 1.0f});
    const Vec3 travel{1.0f, 0.5f, 0.0f};
    dab.strokeDirection = normalize(travel - dab.normal * dot(travel, dab.normal));
    dab.cameraRight = Vec3{1.0f, 0.0f, 0.0f};
    dab.cameraUp = Vec3{0.0f, 1.0f, 0.0f};

    StampRandom random(12345);
    StampDabFrame frame;
    for (int i = 0; i < 3; ++i) {
        frame = makeStampDabFrame(options, image, dab, random);
    }

    // The grid lies in a basis of the dab's plane that does not depend on the stamp code.
    const Vec3 e1 = normalize(cross(dab.cameraUp, dab.normal));
    const Vec3 e2 = cross(dab.normal, e1);
    std::vector<float> weights;
    for (int j = 0; j < kGrid; ++j) {
        for (int i = 0; i < kGrid; ++i) {
            const float a = (2.0f * static_cast<float>(i) / (kGrid - 1) - 1.0f) * kExtent * dab.radius;
            const float b = (2.0f * static_cast<float>(j) / (kGrid - 1) - 1.0f) * kExtent * dab.radius;
            const float height = ((i + j) % 3 - 1) * 0.05f; // -0.05, 0, 0.05: off the plane
            weights.push_back(stampWeight(frame, dab.centre + e1 * a + e2 * b + dab.normal * height));
        }
    }
    return weights;
}

std::vector<float> loadWeights() {
    std::string text;
    std::string error;
    REQUIRE(json::readSettingsFile(fixturePath(), text, error));
    const std::optional<json::Value> document = json::parse(text, error);
    INFO(error);
    REQUIRE(document);
    const json::Value* format = document->find("format");
    REQUIRE((format != nullptr && format->isString() && format->asString() == kFormat));
    const json::Value* rows = document->find("weights");
    REQUIRE((rows != nullptr && rows->isArray() && rows->asArray().size() == kGrid));
    std::vector<float> weights;
    for (const json::Value& row : rows->asArray()) {
        REQUIRE((row.isArray() && row.asArray().size() == kGrid));
        for (const json::Value& value : row.asArray()) {
            REQUIRE(value.isNumber());
            weights.push_back(static_cast<float>(value.asNumber()));
        }
    }
    return weights;
}

} // namespace

TEST_CASE("Golden stamp: a fixed stamp on a fixed dab frame gives the stored weights", "[stamp][golden]") {
    const std::vector<float> expected = loadWeights();
    const std::vector<float> actual = computeWeights();
    REQUIRE(actual.size() == expected.size());
    int nonZero = 0;
    for (std::size_t k = 0; k < actual.size(); ++k) {
        INFO("point " << k % kGrid << ", " << k / kGrid);
        CHECK(std::fabs(actual[k] - expected[k]) <= kTolerance);
        nonZero += expected[k] > 0.0f ? 1 : 0;
    }
    // The fixture is not trivially empty or full: the stamp covers part of the grid.
    CHECK(nonZero > 50);
    CHECK(nonZero < kGrid * kGrid - 50);
}

// Hidden ("[.]"): runs only when named, by tools/regen_golden.py.
TEST_CASE("Regenerate the golden stamp fixture", "[.][regen-golden-stamp]") {
    const std::vector<float> weights = computeWeights();
    std::string text = "{\n  \"format\": \"" + std::string(kFormat) + "\",\n  \"version\": 1,\n";
    text += "  \"note\": \"Regenerated only by tools/regen_golden.py stamp; the inputs are in "
            "tests/sculpt/stamp_golden_test.cpp. Review the diff before committing.\",\n";
    text += "  \"weights\": [\n";
    for (int j = 0; j < kGrid; ++j) {
        text += "    [";
        for (int i = 0; i < kGrid; ++i) {
            char buffer[32];
            const std::to_chars_result result = std::to_chars(
                buffer, buffer + sizeof buffer, weights[static_cast<std::size_t>(j * kGrid + i)]);
            text += (i > 0 ? ", " : "") + std::string(buffer, result.ptr);
        }
        text += j + 1 < kGrid ? "],\n" : "]\n";
    }
    text += "  ]\n}\n";
    std::ofstream file(fixturePath(), std::ios::binary | std::ios::trunc);
    REQUIRE(file);
    file << text;
    REQUIRE(file.good());
    std::cout << "wrote " << weights.size() << " weights to " << fixturePath().string() << '\n';
}
