// Mouse gesture handling on top of the navigation maths (MUDBOX_PARITY §2).

#include "core/input/navigation_controller.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using cumadh::Camera;
using cumadh::Vec2;
using namespace cumadh::input;

namespace {

constexpr Vec2 kViewport{800.0f, 600.0f};
constexpr float kDegrees = 3.14159265359f / 180.0f;

} // namespace

TEST_CASE("Maya: Alt+LMB drag tumbles by the configured rate", "[controller]") {
    NavigationController controller;
    Camera camera;
    REQUIRE(controller.press(MouseButton::Left, Alt, {100, 100}));
    CHECK(controller.move({160, 100}, camera, kViewport));
    CHECK(controller.dragging() == NavAction::Tumble);
    CHECK(controller.move({200, 100}, camera, kViewport)); // deltas accumulate
    CHECK_THAT(camera.yaw, WithinAbs(-100 * 0.5 * kDegrees, 1e-5));
    CHECK(controller.release(MouseButton::Left, {200, 100}) == NavAction::None);
    CHECK_FALSE(controller.active());
    CHECK_FALSE(controller.move({300, 100}, camera, kViewport)); // no longer navigating
}

TEST_CASE("Maya: Alt+MMB tracks, Alt+RMB dollies", "[controller]") {
    NavigationController controller;
    Camera camera;
    REQUIRE(controller.press(MouseButton::Middle, Alt, {0, 0}));
    controller.move({10, 0}, camera, kViewport);
    controller.release(MouseButton::Middle, {10, 0});
    CHECK(camera.focus.x < 0.0f); // the model moved right with the cursor
    CHECK(camera.distance == 5.0f);

    REQUIRE(controller.press(MouseButton::Right, Alt, {0, 0}));
    controller.move({100, 0}, camera, kViewport);
    controller.release(MouseButton::Right, {100, 0});
    CHECK_THAT(camera.distance, WithinRel(5.0 * std::exp(-0.5), 1e-5));
}

TEST_CASE("A diagonal dolly drag moves the camera, along the axis it set out along", "[controller]") {
    // QA 2026-10: right (in) and down (out) summed to nothing, so a drag down and to the right
    // did not dolly, and the tutorial's first step never counted it.
    NavigationController controller;
    Camera camera;
    REQUIRE(controller.press(MouseButton::Right, Alt, {0, 0}));
    for (int i = 1; i <= 10; ++i) {
        controller.move({5.0f * i, 5.0f * i}, camera, kViewport);
    }
    controller.release(MouseButton::Right, {50, 50});
    CHECK_THAT(camera.distance, WithinRel(5.0 * std::exp(-0.25), 1e-5)); // a tie: horizontal, right is in

    // Set out mostly downwards: the vertical motion alone, down is out; the sideways part
    // does not pull it back.
    Camera second;
    REQUIRE(controller.press(MouseButton::Right, Alt, {0, 0}));
    for (int i = 1; i <= 10; ++i) {
        controller.move({1.0f * i + (i % 2 == 0 ? 8.0f : 0.0f), 5.0f * i}, second, kViewport);
    }
    controller.release(MouseButton::Right, {10, 50});
    CHECK_THAT(second.distance, WithinRel(5.0 * std::exp(0.25), 1e-5));
}

TEST_CASE("Unbound input is not navigation", "[controller]") {
    NavigationController controller;
    CHECK_FALSE(controller.press(MouseButton::Left, NoModifier, {0, 0})); // sculpting, later
    CHECK_FALSE(controller.press(MouseButton::Left, Alt | Shift, {0, 0}));
    Camera camera;
    CHECK_FALSE(controller.wheel(1.0f, Ctrl, {0, 0}, camera, kViewport));
    CHECK(camera.distance == 5.0f);
}

TEST_CASE("A press without motion is a click; with motion it is a drag", "[controller]") {
    NavigationController controller;
    Camera camera;
    REQUIRE(controller.press(MouseButton::Middle, Alt, {50, 50}));
    controller.move({51, 51}, camera, kViewport); // inside the click tolerance
    CHECK(camera.focus == cumadh::Vec3{});
    CHECK(controller.release(MouseButton::Middle, {51, 51}) == NavAction::Pivot);

    REQUIRE(controller.press(MouseButton::Middle, Alt, {50, 50}));
    controller.move({70, 50}, camera, kViewport);
    CHECK(controller.release(MouseButton::Middle, {50, 50}) == NavAction::None); // dragged away and back
}

TEST_CASE("The gesture ends only with its own button", "[controller]") {
    NavigationController controller;
    REQUIRE(controller.press(MouseButton::Left, Alt, {0, 0}));
    CHECK(controller.press(MouseButton::Right, NoModifier, {0, 0})); // swallowed
    CHECK(controller.release(MouseButton::Right, {0, 0}) == NavAction::None);
    CHECK(controller.active());
    controller.release(MouseButton::Left, {0, 0});
    CHECK_FALSE(controller.active());
}

TEST_CASE("Switching scheme changes the chords", "[controller]") {
    NavigationController controller;
    controller.setScheme(builtinSchemes()[2]); // Blender
    CHECK_FALSE(controller.press(MouseButton::Left, Alt, {0, 0}));
    REQUIRE(controller.press(MouseButton::Middle, NoModifier, {0, 0}));
    Camera camera;
    controller.move({20, 0}, camera, kViewport);
    CHECK(controller.dragging() == NavAction::Tumble);
}

TEST_CASE("Wheel zooms in by the per-notch factor", "[controller]") {
    NavigationController controller;
    controller.settings().wheelTowardCursor = false;
    Camera camera;
    CHECK(controller.wheel(1.0f, NoModifier, {400, 300}, camera, kViewport));
    CHECK_THAT(camera.distance, WithinRel(5.0 * 0.9, 1e-6));
}
