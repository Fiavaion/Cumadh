// Golden data for the stroke sampler (PRD §7): a fixed recorded pen stroke and the
// exact dab list it gives, in tests/golden/stroke_sampler.json.
//
// The fixture is rewritten only by `python tools/regen_golden.py stroke`, which runs the
// hidden test "[regen-golden]" below; the resulting diff must be reviewed before it is
// committed. The float fields (position, radius, strength, pressure, tilt, direction)
// must match bit for bit: cumadh_core and cumadh_sculpt compile without floating-point
// contraction (cumadh_set_deterministic_fp in cmake/CumadhTargets.cmake), so MSVC, gcc and
// clang, on x64 and arm64, round every float operation the same way; CI shows the same
// bits on Windows, Linux and macOS. The time, a double, may differ by up to kTimeUlps
// units in the last place: it goes through std::hypot, which the C libraries do not
// round correctly (macOS and Linux differ from Windows by 1 or 2 ulp on 11 and 52 of
// the 154 dabs). Float fields are compared as floats (the fixture holds their shortest
// round-trip text).

#include "sculpt/stroke_sampler.h"

#include "core/json/json.h"
#include "stroke_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bit>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;

namespace {

constexpr std::string_view kFormat = "cumadh-golden-stroke";
constexpr uint64_t kTimeUlps = 4;
constexpr std::size_t kInputFields = 6; // time, x, y, pressure, tiltX, tiltY
constexpr std::size_t kDabFields = 10;  // x, y, radius, strength, pressure, tiltX, tiltY, dirX, dirY, time

std::filesystem::path fixturePath() {
    return std::filesystem::path(CUMADH_GOLDEN_DIR) / "stroke_sampler.json";
}

struct Fixture {
    BrushPreset preset;
    std::vector<input::PointerSample> input;
    std::vector<std::array<double, kDabFields>> dabs;
};

Fixture loadFixture() {
    std::string text;
    std::string error;
    REQUIRE(json::readSettingsFile(fixturePath(), text, error));
    const std::optional<json::Value> document = json::parse(text, error);
    INFO(error);
    REQUIRE(document);
    const json::Value* format = document->find("format");
    REQUIRE((format != nullptr && format->isString() && format->asString() == kFormat));

    Fixture fixture;
    const json::Value* preset = document->find("preset");
    REQUIRE(preset != nullptr);
    const std::optional<BrushPreset> parsed = brushPresetFromJson(*preset, error);
    INFO(error);
    REQUIRE(parsed);
    fixture.preset = *parsed;

    const json::Value* input = document->find("input");
    REQUIRE((input != nullptr && input->isArray()));
    for (const json::Value& row : input->asArray()) {
        REQUIRE((row.isArray() && row.asArray().size() == kInputFields));
        const json::Array& v = row.asArray();
        fixture.input.push_back(
            test::penSample(v[0].asNumber(), static_cast<float>(v[1].asNumber()),
                            static_cast<float>(v[2].asNumber()), static_cast<float>(v[3].asNumber()),
                            static_cast<float>(v[4].asNumber()), static_cast<float>(v[5].asNumber())));
    }

    const json::Value* dabs = document->find("dabs");
    REQUIRE((dabs != nullptr && dabs->isArray()));
    for (const json::Value& row : dabs->asArray()) {
        REQUIRE((row.isArray() && row.asArray().size() == kDabFields));
        std::array<double, kDabFields> values{};
        for (std::size_t i = 0; i < kDabFields; ++i) {
            values[i] = row.asArray()[i].asNumber();
        }
        fixture.dabs.push_back(values);
    }
    return fixture;
}

// How many doubles lie between a and b (both finite, of the same sign).
uint64_t ulpsApart(double a, double b) {
    const int64_t difference = std::bit_cast<int64_t>(a) - std::bit_cast<int64_t>(b);
    return static_cast<uint64_t>(difference < 0 ? -difference : difference);
}

std::array<double, kDabFields> fieldsOf(const Dab& dab) {
    return {dab.position.x, dab.position.y, dab.radius,      dab.strength,    dab.pressure,
            dab.tiltX,      dab.tiltY,      dab.direction.x, dab.direction.y, dab.timeSeconds};
}

// Shortest round-trip text: float fields as floats, the time as a double.
std::string numberText(double value, bool isFloat) {
    char buffer[32];
    const std::to_chars_result result =
        isFloat ? std::to_chars(buffer, buffer + sizeof buffer, static_cast<float>(value))
                : std::to_chars(buffer, buffer + sizeof buffer, value);
    return std::string(buffer, result.ptr);
}

// One compact row per line keeps the fixture small and its diffs readable.
template <std::size_t N>
std::string row(const std::array<double, N>& values, std::size_t doubleField) {
    std::string text = "[";
    for (std::size_t i = 0; i < N; ++i) {
        text += (i > 0 ? ", " : "") + numberText(values[i], i != doubleField);
    }
    return text + "]";
}

} // namespace

TEST_CASE("Golden stroke: the recorded stroke gives the stored dab list", "[stroke][golden]") {
    const Fixture fixture = loadFixture();
    REQUIRE(fixture.input.size() > 50);
    const std::vector<Dab> dabs = sampleStroke(fixture.input, fixture.preset);

    REQUIRE(dabs.size() == fixture.dabs.size());
    for (std::size_t i = 0; i < dabs.size(); ++i) {
        const std::array<double, kDabFields> actual = fieldsOf(dabs[i]);
        for (std::size_t f = 0; f < kDabFields; ++f) {
            INFO("dab " << i << ", field " << f);
            if (f == kDabFields - 1) { // the time, a double
                CHECK(ulpsApart(actual[f], fixture.dabs[i][f]) <= kTimeUlps);
            } else {
                CHECK(static_cast<float>(actual[f]) == static_cast<float>(fixture.dabs[i][f]));
            }
        }
    }
}

// Hidden ("[.]"): runs only when named, by tools/regen_golden.py.
TEST_CASE("Regenerate the golden stroke fixture", "[.][regen-golden]") {
    const Fixture fixture = loadFixture();
    const std::vector<Dab> dabs = sampleStroke(fixture.input, fixture.preset);

    std::string preset = json::write(toJson(fixture.preset));
    preset.pop_back(); // the writer's final newline
    std::string indented;
    for (const char c : preset) {
        indented += c;
        if (c == '\n') {
            indented += "  ";
        }
    }

    std::string text = "{\n  \"format\": \"" + std::string(kFormat) + "\",\n  \"version\": 1,\n";
    text += "  \"note\": \"Regenerated only by tools/regen_golden.py stroke; review the diff before "
            "committing.\",\n";
    text += "  \"preset\": " + indented + ",\n";
    text += "  \"input\": [\n";
    for (std::size_t i = 0; i < fixture.input.size(); ++i) {
        const input::PointerSample& s = fixture.input[i];
        const std::array<double, kInputFields> values = {s.timeSeconds, s.position.x, s.position.y,
                                                         s.pressure,    s.tiltX,      s.tiltY};
        text += "    " + row(values, 0) + (i + 1 < fixture.input.size() ? ",\n" : "\n");
    }
    text += "  ],\n  \"dabs\": [\n";
    for (std::size_t i = 0; i < dabs.size(); ++i) {
        text += "    " + row(fieldsOf(dabs[i]), kDabFields - 1) + (i + 1 < dabs.size() ? ",\n" : "\n");
    }
    text += "  ]\n}\n";

    std::ofstream file(fixturePath(), std::ios::binary | std::ios::trunc);
    REQUIRE(file);
    file << text;
    REQUIRE(file.good());
    std::cout << "wrote " << dabs.size() << " dabs to " << fixturePath().string() << '\n';
}
