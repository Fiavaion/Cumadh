// Navigation schemes as data (PRD D8, MUDBOX_PARITY §2).

#include "core/input/navigation_scheme.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace cre::input;

namespace {

std::string schemeWith(std::string_view bindings) {
    return std::string(R"({"format": "cre-navigation-scheme", "version": 1, "id": "mine", "name": "Mine",
        "bindings": [)") +
           std::string(bindings) + "]}";
}

constexpr std::string_view kBasics = R"({"action": "tumble", "input": "left-drag", "modifiers": ["alt"]},
    {"action": "track", "input": "middle-drag", "modifiers": ["alt"]},
    {"action": "dolly", "input": "right-drag", "modifiers": ["alt", "ctrl"]})";

std::string parseError(const std::string& text) {
    std::string error;
    CHECK_FALSE(parseNavigationScheme(text, error));
    return error;
}

} // namespace

TEST_CASE("Builtin schemes: Maya first and default, then ZBrush and Blender", "[scheme]") {
    const auto& schemes = builtinSchemes();
    REQUIRE(schemes.size() == 3);
    CHECK(schemes[0].id == kDefaultSchemeId);
    CHECK(schemes[1].id == "zbrush");
    CHECK(schemes[2].id == "blender");

    // PRD D8: Alt+LMB tumble, Alt+MMB track, Alt+RMB dolly; §2 Alt+MMB click pivot.
    const NavigationScheme& maya = schemes[0];
    CHECK(maya.match(InputKind::Drag, MouseButton::Left, Alt) == NavAction::Tumble);
    CHECK(maya.match(InputKind::Drag, MouseButton::Middle, Alt) == NavAction::Track);
    CHECK(maya.match(InputKind::Drag, MouseButton::Right, Alt) == NavAction::Dolly);
    CHECK(maya.match(InputKind::Click, MouseButton::Middle, Alt) == NavAction::Pivot);
    CHECK(maya.match(InputKind::Wheel, MouseButton::None, NoModifier) == NavAction::Zoom);
    // Exact modifiers only: plain LMB (sculpting later) and Ctrl+Alt+LMB are not navigation.
    CHECK(maya.match(InputKind::Drag, MouseButton::Left, NoModifier) == NavAction::None);
    CHECK(maya.match(InputKind::Drag, MouseButton::Left, Alt | Ctrl) == NavAction::None);

    // §2: ZBrush navigates with RMB and no Alt; Blender with MMB.
    CHECK(schemes[1].match(InputKind::Drag, MouseButton::Right, NoModifier) == NavAction::Tumble);
    CHECK(schemes[2].match(InputKind::Drag, MouseButton::Middle, NoModifier) == NavAction::Tumble);
    CHECK(schemes[2].match(InputKind::Drag, MouseButton::Middle, Shift) == NavAction::Track);
}

TEST_CASE("Scheme JSON: write then parse round-trips every builtin", "[scheme]") {
    for (const NavigationScheme& scheme : builtinSchemes()) {
        std::string error;
        const std::optional<NavigationScheme> reread =
            parseNavigationScheme(writeNavigationScheme(scheme), error);
        INFO(error);
        REQUIRE(reread);
        CHECK(*reread == scheme);
    }
}

TEST_CASE("Scheme JSON: a user scheme parses with modifier sets", "[scheme]") {
    std::string error;
    const auto scheme = parseNavigationScheme(schemeWith(kBasics), error);
    INFO(error);
    REQUIRE(scheme);
    CHECK(scheme->id == "mine");
    CHECK(scheme->match(InputKind::Drag, MouseButton::Right, Alt | Ctrl) == NavAction::Dolly);
    CHECK(scheme->match(InputKind::Drag, MouseButton::Right, Alt) == NavAction::None);
}

TEST_CASE("Scheme JSON: invalid documents are rejected with a reason", "[scheme]") {
    CHECK(parseError("[]").find("JSON object") != std::string::npos);
    CHECK(parseError(R"({"format": "other", "version": 1})").find("not a navigation scheme") !=
          std::string::npos);
    CHECK(parseError(R"({"format": "cre-navigation-scheme", "version": 2})").find("version") !=
          std::string::npos);
    CHECK(parseError(schemeWith(R"({"action": "spin", "input": "left-drag"})")).find("unknown action") !=
          std::string::npos);
    CHECK(parseError(schemeWith(R"({"action": "tumble", "input": "left-click"})")).find("cannot be bound") !=
          std::string::npos);
    CHECK(parseError(schemeWith(R"({"action": "tumble", "input": "left-drag", "modifiers": ["hyper"]})"))
              .find("unknown modifier") != std::string::npos);
    CHECK(parseError(schemeWith(std::string(kBasics) +
                                R"(, {"action": "track", "input": "left-drag", "modifiers": ["alt"]})"))
              .find("bound twice") != std::string::npos);
    CHECK(parseError(schemeWith(R"({"action": "tumble", "input": "left-drag"})")).find("missing track") !=
          std::string::npos);
}
