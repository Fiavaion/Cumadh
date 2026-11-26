// The small JSON reader/writer used for settings files.

#include "core/json/format_name.h"
#include "core/json/json.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <clocale>
#include <string>

using Catch::Matchers::ContainsSubstring;
using cumadh::json::Array;
using cumadh::json::Object;
using cumadh::json::Value;

namespace {

Value parseOk(std::string_view text) {
    std::string error;
    std::optional<Value> value = cumadh::json::parse(text, error);
    INFO(error);
    REQUIRE(value);
    return *value;
}

std::string parseError(std::string_view text) {
    std::string error;
    CHECK_FALSE(cumadh::json::parse(text, error));
    return error;
}

} // namespace

TEST_CASE("JSON: scalars, arrays and objects", "[json]") {
    CHECK(parseOk("null").isNull());
    CHECK(parseOk(" true ").asBool());
    CHECK_FALSE(parseOk("false").asBool());
    CHECK(parseOk("-12.5e1").asNumber() == -125.0);
    CHECK(parseOk("0").asNumber() == 0.0);
    CHECK(parseOk("\"a\\\"b\\\\c\\n\\u00e9\"").asString() == "a\"b\\c\n\xC3\xA9");
    CHECK(parseOk("\"\\ud83d\\ude00\"").asString() == "\xF0\x9F\x98\x80"); // surrogate pair

    const Value doc = parseOk(R"({"b": [1, 2, {"c": null}], "a": "x"})");
    REQUIRE(doc.isObject());
    CHECK(doc.asObject()[0].first == "b"); // file order kept
    CHECK(doc.find("a")->asString() == "x");
    CHECK(doc.find("b")->asArray().size() == 3);
    CHECK(doc.find("b")->asArray()[2].find("c")->isNull());
    CHECK(doc.find("missing") == nullptr);
}

TEST_CASE("JSON: errors carry line and column", "[json]") {
    CHECK(parseError("{\n  \"a\" 1\n}") == "line 2, column 7: expected ':'");
    CHECK(parseError("[1, 2") == "line 1, column 6: expected ',' or ']'");
    CHECK(parseError("{\"a\": 1, \"a\": 2}").find("duplicate member") != std::string::npos);
    CHECK_FALSE(parseError("01").empty());            // leading zero
    CHECK_FALSE(parseError("1.").empty());            // no fraction digits
    CHECK_FALSE(parseError("[1,]").empty());          // trailing comma
    CHECK_FALSE(parseError("\"tab\there\"").empty()); // raw control character
    CHECK_FALSE(parseError("\"\\ud83d\"").empty());   // lone surrogate
    CHECK_FALSE(parseError("1e999").empty());         // out of range
    CHECK_FALSE(parseError("true false").empty());    // trailing text
}

TEST_CASE("JSON: nesting deeper than the limit is refused", "[json]") {
    // Balanced, so the only thing wrong with it is the depth.
    const std::string deep = std::string(200, '[') + std::string(200, ']');
    CHECK_THAT(parseError(deep), ContainsSubstring("nesting is too deep"));
    const int allowed = cumadh::json::kMaxDepth;
    const std::string limit = std::string(static_cast<std::size_t>(allowed), '[') +
                              std::string(static_cast<std::size_t>(allowed), ']');
    parseOk(limit);
}

TEST_CASE("JSON: duplicate check stays fast for objects with many keys", "[json]") {
    // A linear duplicate scan made this quadratic: 100 000 keys took over ten seconds.
    std::string text = "{";
    constexpr int kKeys = 100'000;
    for (int i = 0; i < kKeys; ++i) {
        text += (i == 0 ? "\"k" : ",\"k") + std::to_string(i) + "\":0";
    }
    text += "}";
    const auto start = std::chrono::steady_clock::now();
    const Value doc = parseOk(text);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(doc.asObject().size() == kKeys);
    CHECK(seconds < 3.0);
    CHECK_THAT(parseError(R"({"a": 1, "b": 2, "a": 3})"), ContainsSubstring("duplicate member \"a\""));
}

TEST_CASE("JSON: write then parse round-trips", "[json]") {
    const Value original = Object{
        {"name", "Cumadh"},  {"count", 3},
        {"ratio", 0.1},      {"flags", Array{true, false, nullptr}},
        {"empty", Object{}}, {"text", "quote \" tab \t"},
    };
    const std::string text = cumadh::json::write(original);
    CHECK(text.find("\"count\": 3,") != std::string::npos);   // integers without a fraction
    CHECK(text.find("\"ratio\": 0.1,") != std::string::npos); // the shortest exact digits
    CHECK(parseOk(text) == original);
}

TEST_CASE("JSON: numbers are written with the fewest digits that read back exactly", "[json]") {
    for (const double n : {0.1, 6.06, 1.0 / 3.0, 2.0 / 3.0, 1e-300, 123456.789, 5e-324}) {
        const std::string text = cumadh::json::write(Value(n));
        CHECK(parseOk(text).asNumber() == n);
    }
    CHECK(cumadh::json::write(Value(6.06)) == "6.06\n");
}

TEST_CASE("JSON: numbers are written with a '.' whatever the C locale", "[json][locale]") {
    // Qt sets the C locale to the user's; German, French and Irish-in-Germany users
    // have ',' as the decimal separator.
    const std::string previous = std::setlocale(LC_ALL, nullptr);
    bool commaLocale = false;
    for (const char* name :
         {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "de-DE", "German_Germany.1252", "fr_FR.UTF-8", "fr_FR"}) {
        if (std::setlocale(LC_ALL, name) != nullptr && std::localeconv()->decimal_point[0] == ',') {
            commaLocale = true;
            break;
        }
    }
    if (!commaLocale) {
        std::setlocale(LC_ALL, previous.c_str());
        SKIP("no locale with a decimal comma is installed");
    }
    const std::string text = cumadh::json::write(Value(0.5));
    const std::string tenth = cumadh::json::write(Array{0.1, 2.0 / 3.0});
    std::setlocale(LC_ALL, previous.c_str());
    CHECK(text == "0.5\n");
    CHECK(parseOk(tenth) == Value(Array{0.1, 2.0 / 3.0}));
}

TEST_CASE("JSON: settings files over 1 MiB are refused", "[json]") {
    cumadh::test::TempFile file("cumadh_settings", ".json");
    std::string text;
    std::string error;
    REQUIRE(cumadh::test::writeFile(file.path(), "{\"a\": 1}"));
    REQUIRE(cumadh::json::readSettingsFile(file.path(), text, error));
    CHECK(text == "{\"a\": 1}");

    std::string large = "{\"a\": \"" + std::string(cumadh::json::kMaxSettingsFileBytes, 'x') + "\"}";
    REQUIRE(cumadh::test::writeFile(file.path(), large));
    CHECK_FALSE(cumadh::json::readSettingsFile(file.path(), text, error));
    CHECK_THAT(error, ContainsSubstring("too large"));

    CHECK_FALSE(cumadh::json::readSettingsFile(file.path().string() + ".absent", text, error));
    CHECK_THAT(error, ContainsSubstring("could not open"));
}

TEST_CASE("format names match their own kind, and its pre-rename cre- spelling", "[json]") {
    // ADR-033: files written while Cumadh was called Cré still read (PRD D11).
    using cumadh::json::isFormatName;
    CHECK(isFormatName("cumadh-hotkeys", "cumadh-hotkeys"));
    CHECK(isFormatName("cre-hotkeys", "cumadh-hotkeys"));
    CHECK(isFormatName("cre-navigation-scheme", "cumadh-navigation-scheme"));
    CHECK_FALSE(isFormatName("cre-lights", "cumadh-hotkeys"));
    CHECK_FALSE(isFormatName("cre-hotkeys-x", "cumadh-hotkeys"));
    CHECK_FALSE(isFormatName("cre-", "cumadh-hotkeys"));
    CHECK_FALSE(isFormatName("hotkeys", "cumadh-hotkeys"));
    CHECK_FALSE(isFormatName("CRE-hotkeys", "cumadh-hotkeys"));
    CHECK_FALSE(isFormatName("", "cumadh-hotkeys"));
}
