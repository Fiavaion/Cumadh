// The small JSON reader/writer used for settings files.

#include "core/json/json.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using cre::json::Array;
using cre::json::Object;
using cre::json::Value;

namespace {

Value parseOk(std::string_view text) {
    std::string error;
    std::optional<Value> value = cre::json::parse(text, error);
    INFO(error);
    REQUIRE(value);
    return *value;
}

std::string parseError(std::string_view text) {
    std::string error;
    CHECK_FALSE(cre::json::parse(text, error));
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
    CHECK_FALSE(parseError("01").empty());                  // leading zero
    CHECK_FALSE(parseError("1.").empty());                  // no fraction digits
    CHECK_FALSE(parseError("[1,]").empty());                // trailing comma
    CHECK_FALSE(parseError("\"tab\there\"").empty());       // raw control character
    CHECK_FALSE(parseError("\"\\ud83d\"").empty());         // lone surrogate
    CHECK_FALSE(parseError("1e999").empty());               // out of range
    CHECK_FALSE(parseError("true false").empty());          // trailing text
    CHECK_FALSE(parseError(std::string(200, '[')).empty()); // too deep
}

TEST_CASE("JSON: write then parse round-trips", "[json]") {
    const Value original = Object{
        {"name", "Cré"},     {"count", 3},
        {"ratio", 0.1},      {"flags", Array{true, false, nullptr}},
        {"empty", Object{}}, {"text", "quote \" tab \t"},
    };
    const std::string text = cre::json::write(original);
    CHECK(text.find("\"count\": 3,") != std::string::npos);   // integers without a fraction
    CHECK(text.find("\"ratio\": 0.1,") != std::string::npos); // the shortest exact digits
    CHECK(parseOk(text) == original);
}

TEST_CASE("JSON: numbers are written with the fewest digits that read back exactly", "[json]") {
    for (const double n : {0.1, 6.06, 1.0 / 3.0, 2.0 / 3.0, 1e-300, 123456.789, 5e-324}) {
        const std::string text = cre::json::write(Value(n));
        CHECK(parseOk(text).asNumber() == n);
    }
    CHECK(cre::json::write(Value(6.06)) == "6.06\n");
}
