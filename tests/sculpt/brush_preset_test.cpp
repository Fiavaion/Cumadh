// BrushPreset parameters and their JSON form (ARCHITECTURE §4, MUDBOX_PARITY §3).

#include "sculpt/brush_preset.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

using namespace cumadh;
using namespace cumadh::sculpt;
using Catch::Matchers::ContainsSubstring;

namespace {

// A preset document with `members` added after the required ones.
std::string presetWith(std::string_view members) {
    std::string text = R"({"format": "cumadh-brush-preset", "version": 1, "name": "Mine")";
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
    CHECK_THAT(text, ContainsSubstring("\"format\": \"cumadh-brush-preset\""));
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
    CHECK_THAT(rejection(R"({"format": "cumadh-navigation-scheme", "version": 1, "name": "x"})"),
               ContainsSubstring("not a brush preset"));
    CHECK_THAT(rejection(R"({"format": "cumadh-brush-preset", "version": 3, "name": "x"})"),
               ContainsSubstring("unsupported brush preset version (expected 1 or 2)"));
    CHECK_THAT(rejection(R"({"format": "cumadh-brush-preset", "version": 1})"),
               ContainsSubstring("\"name\""));
    CHECK_THAT(rejection(R"({"format": "cumadh-brush-preset", "version": 1, "name": ""})"),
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

// ---- Version 2: brush, stamp, stencil ------------------------------------------------

TEST_CASE("Brush preset JSON v2: brush, stamp and stencil round-trip", "[brush][json]") {
    BrushPreset preset;
    preset.name = "Pores";
    preset.brush = "imprint";
    preset.stamp.enabled = true;
    preset.stamp.image = "Skin Pores";
    preset.stamp.rotation = StampRotation::Random;
    preset.stamp.randomScale = 0.3f;
    preset.stamp.invert = true;
    preset.stamp.overrideSpacing = true;
    preset.stamp.spacing = 1.5f;
    preset.stencil.enabled = true;
    preset.stencil.image = "Fabric";
    preset.stencil.opacity = 0.45f;
    preset.stencil.tile = true;

    const std::string text = writeBrushPreset(preset);
    CHECK_THAT(text, ContainsSubstring("\"version\": 2,"));
    CHECK_THAT(text, ContainsSubstring("\"brush\": \"imprint\""));
    CHECK_THAT(text, ContainsSubstring("\"rotation\": \"random\""));
    std::string error;
    const std::optional<BrushPreset> back = parseBrushPreset(text, error);
    INFO(error);
    REQUIRE(back);
    CHECK(*back == preset);
    CHECK(writeBrushPreset(*back) == text);
}

TEST_CASE("Brush preset JSON: a version 1 file migrates to version 2", "[brush][json]") {
    // PRD D11: M2's files stay readable. The brush comes from the name, ignoring case.
    std::string error;
    const std::optional<BrushPreset> wax = parseBrushPreset(
        R"({"format": "cumadh-brush-preset", "version": 1, "name": "wAX", "size": 22, "spacing": 0.3})",
        error);
    INFO(error);
    REQUIRE(wax);
    CHECK(wax->brush == "wax");
    CHECK(wax->name == "wAX");
    CHECK(wax->size == 22.0f);
    CHECK(wax->spacing == 0.3f);
    CHECK(wax->stamp == StampOptions{});
    CHECK(wax->stencil == StencilOptions{});

    const std::optional<BrushPreset> mine = parseBrushPreset(presetWith(""), error);
    REQUIRE(mine);
    CHECK(mine->brush == "sculpt");

    // Version 1 had no "brush" or "stamp": such members are ignored, as M2 ignored them.
    const std::optional<BrushPreset> extra =
        parseBrushPreset(presetWith(R"("brush": "nonsense", "stamp": {"scale": -1})"), error);
    REQUIRE(extra);
    CHECK(extra->brush == "sculpt");
    CHECK(extra->stamp == StampOptions{});

    // Written back, it is a version 2 file that reads the same.
    const std::optional<BrushPreset> again = parseBrushPreset(writeBrushPreset(*wax), error);
    REQUIRE(again);
    CHECK(*again == *wax);
}

TEST_CASE("Brush preset JSON v2: bad brush, stamp and stencil members are rejected", "[brush][json]") {
    const auto v2 = [](std::string_view members) {
        return R"({"format": "cumadh-brush-preset", "version": 2, "name": "x", )" + std::string(members) +
               "}";
    };
    CHECK_THAT(rejection(v2(R"("brush": "hammer")")),
               ContainsSubstring("\"brush\": unknown brush \"hammer\""));
    CHECK_THAT(rejection(v2(R"("brush": 3)")), ContainsSubstring("\"brush\" must be a string"));
    CHECK_THAT(rejection(v2(R"("stamp": {"rotation": "sideways"})")),
               ContainsSubstring("\"stamp\": \"rotation\" must be"));
    CHECK_THAT(rejection(v2(R"("stamp": {"scale": 0})")), ContainsSubstring("\"stamp\": \"scale\""));
    CHECK_THAT(rejection(v2(R"("stamp": true)")), ContainsSubstring("\"stamp\": must be an object"));
    CHECK_THAT(rejection(v2(R"("stencil": {"opacity": -0.1})")),
               ContainsSubstring("\"stencil\": \"opacity\""));

    std::string error;
    const std::optional<BrushPreset> minimal =
        parseBrushPreset(R"({"format": "cumadh-brush-preset", "version": 2, "name": "x"})", error);
    REQUIRE(minimal);
    CHECK(minimal->brush == "sculpt");
}

TEST_CASE("Brush preset: a stamp may override the dab spacing", "[brush]") {
    BrushPreset preset;
    preset.spacing = 0.2f;
    preset.stamp.spacing = 1.2f;
    CHECK(effectiveSpacing(preset) == 0.2f);
    preset.stamp.overrideSpacing = true;
    CHECK(effectiveSpacing(preset) == 0.2f); // the stamp is not in use
    preset.stamp.enabled = true;
    CHECK(effectiveSpacing(preset) == 1.2f);
    preset.stamp.overrideSpacing = false;
    CHECK(effectiveSpacing(preset) == 0.2f);
}
