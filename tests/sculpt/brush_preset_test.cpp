// BrushPreset parameters and their JSON form (ARCHITECTURE §4, MUDBOX_PARITY §3).

#include "sculpt/brush_preset.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

using namespace cre;
using namespace cre::sculpt;
using Catch::Matchers::ContainsSubstring;

namespace {

// A preset document with `members` added after the required ones.
std::string presetWith(std::string_view members) {
    std::string text = R"({"format": "cre-brush-preset", "version": 1, "name": "Mine")";
    if (!members.empty()) {
        text += ", ";
        text += members;
    }
    return text + "}";
}

std::string rejection(const std::string& text) {
    std::string error;
    CHECK_FALSE(parseBrushPreset(text, error));
    return error;
}

} // namespace

TEST_CASE("Brush preset defaults: the Sculpt tool's", "[brush]") {
    const BrushPreset preset;
    CHECK(preset.name == "Sculpt");
    CHECK(preset.size == 15.0f);     // MUDBOX_PARITY §3 table
    CHECK(preset.strength == 25.0f); // MUDBOX_PARITY §3 table
    CHECK(preset.falloff == defaultFalloff());
    CHECK_FALSE(preset.steadyStroke);
    CHECK(preset.smoothing == 0.0f);
    CHECK_FALSE(preset.sizeOnPressure.enabled);
    CHECK(preset.strengthOnPressure.enabled);
    CHECK(preset.sizeOnPressure.curve == linearPressureCurve());
    CHECK(linearPressureCurve().evaluate(0.3f) == Catch::Approx(0.3f));
}

TEST_CASE("Brush preset JSON: default and edited presets round-trip exactly", "[brush][json]") {
    BrushPreset edited;
    edited.name = "Wax, soft";
    edited.size = 42.5f;
    edited.strength = 7.3f;
    edited.falloff = findFalloffPreset("ring")->curve;
    edited.spacing = 0.37f;
    edited.steadyStroke = true;
    edited.steadyStrokeDistance = 12.25f;
    edited.smoothing = 6.0f;
    edited.sizeOnPressure.enabled = true;
    edited.sizeOnPressure.curve = findFalloffPreset("soft")->curve;
    edited.strengthOnPressure.enabled = false;
    edited.strengthOnPressure.curve = findFalloffPreset("sharp")->curve;

    for (const BrushPreset& preset : {BrushPreset{}, edited}) {
        INFO(preset.name);
        const std::string text = writeBrushPreset(preset);
        std::string error;
        const std::optional<BrushPreset> back = parseBrushPreset(text, error);
        INFO(error);
        REQUIRE(back);
        CHECK(*back == preset);
        CHECK(writeBrushPreset(*back) == text); // stable when written again
    }
    const std::string text = writeBrushPreset(edited);
    CHECK_THAT(text, ContainsSubstring("\"strength\": 7.3,"));
    CHECK_THAT(text, ContainsSubstring("\"format\": \"cre-brush-preset\""));
}

TEST_CASE("Brush preset JSON: members left out take their defaults", "[brush][json]") {
    std::string error;
    const std::optional<BrushPreset> preset = parseBrushPreset(presetWith(R"("size": 30)"), error);
    INFO(error);
    REQUIRE(preset);
    BrushPreset expected;
    expected.name = "Mine";
    expected.size = 30.0f;
    CHECK(*preset == expected);

    const std::optional<BrushPreset> steady =
        parseBrushPreset(presetWith(R"("steadyStroke": {"enabled": true})"), error);
    REQUIRE(steady);
    CHECK(steady->steadyStroke);
    CHECK(steady->steadyStrokeDistance == BrushPreset{}.steadyStrokeDistance);
}

TEST_CASE("Brush preset JSON: malformed documents are rejected with a reason", "[brush][json]") {
    CHECK_THAT(rejection("[1, 2]"), ContainsSubstring("must be a JSON object"));
    CHECK_THAT(rejection("{\"format\": "), ContainsSubstring("line 1"));
    CHECK_THAT(rejection(R"({"format": "cre-navigation-scheme", "version": 1, "name": "x"})"),
               ContainsSubstring("not a brush preset"));
    CHECK_THAT(rejection(R"({"format": "cre-brush-preset", "version": 2, "name": "x"})"),
               ContainsSubstring("version"));
    CHECK_THAT(rejection(R"({"format": "cre-brush-preset", "version": 1})"), ContainsSubstring("\"name\""));
    CHECK_THAT(rejection(R"({"format": "cre-brush-preset", "version": 1, "name": ""})"),
               ContainsSubstring("\"name\""));

    CHECK_THAT(rejection(presetWith(R"("size": 0)")), ContainsSubstring("\"size\" must be above 0"));
    CHECK_THAT(rejection(presetWith(R"("size": 10001)")), ContainsSubstring("at most 10000"));
    CHECK_THAT(rejection(presetWith(R"("size": "15")")), ContainsSubstring("\"size\" must be a number"));
    CHECK_THAT(rejection(presetWith(R"("strength": 100.5)")),
               ContainsSubstring("\"strength\" must be from 0 to 100"));
    CHECK_THAT(rejection(presetWith(R"("strength": -1)")), ContainsSubstring("\"strength\""));
    CHECK_THAT(rejection(presetWith(R"("spacing": 0)")),
               ContainsSubstring("\"spacing\" must be from 0.01 to 10"));
    CHECK_THAT(rejection(presetWith(R"("spacing": 11)")), ContainsSubstring("\"spacing\""));
    CHECK_THAT(rejection(presetWith(R"("smoothing": 201)")), ContainsSubstring("\"smoothing\""));
    CHECK_THAT(rejection(presetWith(R"("steadyStroke": true)")),
               ContainsSubstring("\"steadyStroke\" must be an object"));
    CHECK_THAT(rejection(presetWith(R"("steadyStroke": {"enabled": "yes"})")),
               ContainsSubstring("\"steadyStroke\": \"enabled\" must be true or false"));
    CHECK_THAT(rejection(presetWith(R"("steadyStroke": {"distance": -2})")),
               ContainsSubstring("\"steadyStroke\": \"distance\""));
    CHECK_THAT(rejection(presetWith(R"("falloff": [[0, 1], [0.5, 1], [0.5, 0], [1, 0]])")),
               ContainsSubstring("\"falloff\": point 3: x must be greater"));
    CHECK_THAT(rejection(presetWith(R"("sizeOnPressure": [[0, 0], [1, 1]])")),
               ContainsSubstring("\"sizeOnPressure\" must be an object"));
    CHECK_THAT(rejection(presetWith(R"("strengthOnPressure": {"curve": [[0, 0], [0.5, 1]]})")),
               ContainsSubstring("\"strengthOnPressure\": \"curve\": the first point must be at x = 0"));
}
