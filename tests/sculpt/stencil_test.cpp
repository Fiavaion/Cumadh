// Stencils (MUDBOX_PARITY §5 "Stencils (screen-projected)", §8 stencil hotkeys).

#include "sculpt/stencil.h"

#include "test_printers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

// 4 x 2, row-major, top row first: every texel different.
AlphaImage fourByTwo() {
    std::string error;
    const std::vector<uint8_t> bytes = {0, 51, 102, 153, 204, 255, 25, 76};
    std::optional<AlphaImage> image = AlphaImage::fromBytes(4, 2, bytes, error);
    REQUIRE(image);
    return *image;
}

StencilFrame frameOf(const AlphaImage& image, const StencilPlacement& placement,
                     StencilOptions options = {}) {
    return makeStencilFrame(options, placement, image);
}

} // namespace

TEST_CASE("Stencil: the weight at each texel's screen centre is that texel", "[stencil]") {
    const AlphaImage image = fourByTwo();
    StencilPlacement placement;
    placement.centre = {100.0f, 50.0f};
    placement.scale = 10.0f;
    const StencilFrame frame = frameOf(image, placement);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 4; ++x) {
            INFO("texel " << x << ", " << y);
            // Image (x + 0.5, y + 0.5) lies (x + 0.5 - 2, y + 0.5 - 1) x 10 from the centre.
            const Vec2 screen{100.0f + (static_cast<float>(x) - 1.5f) * 10.0f,
                              50.0f + (static_cast<float>(y) - 0.5f) * 10.0f};
            CHECK(stencilWeight(frame, screen) == Approx(image.texel(x, y)).margin(1e-6));
            CHECK(stencilImageToScreen(placement, 4, 2,
                                       Vec2{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f}) ==
                  screen);
        }
    }
    // The image covers [80, 120] x [40, 60]; outside it the stencil is black.
    CHECK(stencilWeight(frame, {121.0f, 50.0f}) == 0.0f);
    CHECK(stencilWeight(frame, {100.0f, 39.0f}) == 0.0f);
}

TEST_CASE("Stencil: the angle turns the image clockwise on screen", "[stencil]") {
    const AlphaImage image = fourByTwo();
    StencilPlacement placement; // centre (0, 0), scale 1
    placement.angle = 90.0f;
    const StencilFrame frame = frameOf(image, placement);
    // Turned a quarter clockwise, the image's x axis points down the screen and its y
    // axis to the left: texel (3, 0), 1.5 right of and 0.5 above the centre, lies at
    // screen (0.5, 1.5).
    CHECK(stencilWeight(frame, {0.5f, 1.5f}) == Approx(image.texel(3, 0)).margin(1e-5));
    CHECK(stencilWeight(frame, {-0.5f, -1.5f}) == Approx(image.texel(0, 1)).margin(1e-5));
    CHECK(stencilImageToScreen(placement, 4, 2, {3.5f, 0.5f}).x == Approx(0.5f).margin(1e-5));
    CHECK(stencilImageToScreen(placement, 4, 2, {3.5f, 0.5f}).y == Approx(1.5f).margin(1e-5));
}

TEST_CASE("Stencil: tile, invert and opacity", "[stencil]") {
    const AlphaImage image = fourByTwo();
    StencilPlacement placement;
    placement.centre = {100.0f, 50.0f};
    placement.scale = 10.0f;
    const Vec2 texel10{95.0f, 45.0f}; // texel (1, 0)
    const Vec2 widthRight{40.0f, 0.0f};

    StencilOptions options;
    options.tile = true;
    const StencilFrame tiled = frameOf(image, placement, options);
    CHECK(stencilWeight(tiled, texel10 + widthRight) == Approx(image.texel(1, 0)).margin(1e-5));
    CHECK(stencilWeight(tiled, texel10 - widthRight * 3.0f) == Approx(image.texel(1, 0)).margin(1e-5));
    CHECK(stencilWeight(tiled, texel10 + Vec2{0.0f, 20.0f}) == Approx(image.texel(1, 0)).margin(1e-5));

    options = StencilOptions{};
    options.invert = true;
    const StencilFrame inverted = frameOf(image, placement, options);
    CHECK(stencilWeight(inverted, texel10) == Approx(1.0f - image.texel(1, 0)).margin(1e-6));
    CHECK(stencilWeight(inverted, {500.0f, 500.0f}) == 1.0f); // outside: 1 - black

    options = StencilOptions{};
    options.opacity = 0.25f;
    const StencilFrame faint = frameOf(image, placement, options);
    CHECK(stencilWeight(faint, texel10) == Approx(1.0f - 0.25f * (1.0f - image.texel(1, 0))).margin(1e-6));
    CHECK(stencilWeight(faint, {500.0f, 500.0f}) == Approx(0.75f));
    options.opacity = 0.0f;
    CHECK(stencilWeight(frameOf(image, placement, options), texel10) == 1.0f); // off
}

TEST_CASE("Stencil drags: move, rotate and scale from pixel deltas", "[stencil]") {
    StencilPlacement start;
    start.centre = {400.0f, 300.0f};
    start.angle = 10.0f;
    start.scale = 2.0f;

    const StencilPlacement moved = dragStencil(start, StencilDrag::Move, {15.0f, -4.0f});
    CHECK(moved.centre == Vec2{415.0f, 296.0f});
    CHECK(moved.angle == start.angle);
    CHECK(moved.scale == start.scale);

    const StencilPlacement turned = dragStencil(start, StencilDrag::Rotate, {40.0f, 99.0f});
    CHECK(turned.angle == Approx(30.0f)); // 0.5 degree per pixel right, vertical ignored
    CHECK(turned.centre == start.centre);
    CHECK(dragStencil(start, StencilDrag::Rotate, {360.0f, 0.0f}).angle == Approx(-170.0f)); // wrapped

    const StencilPlacement grown = dragStencil(start, StencilDrag::Scale, {200.0f, 0.0f});
    CHECK(grown.scale == Approx(4.0f)); // doubles every 200 px
    CHECK(grown.centre == start.centre);
    CHECK(dragStencil(start, StencilDrag::Scale, {-200.0f, 0.0f}).scale == Approx(1.0f));
    CHECK(dragStencil(start, StencilDrag::Scale, {5000.0f, 0.0f}).scale == StencilPlacement::kMaxScale);
    CHECK(dragStencil(start, StencilDrag::Scale, {-5000.0f, 0.0f}).scale == StencilPlacement::kMinScale);
}

TEST_CASE("Stencil drags: many small deltas equal their sum", "[stencil]") {
    StencilPlacement start;
    start.centre = {10.0f, 20.0f};
    start.angle = 170.0f;
    start.scale = 0.5f;
    for (const StencilDrag mode : {StencilDrag::Move, StencilDrag::Rotate, StencilDrag::Scale}) {
        StencilPlacement stepwise = start;
        for (int i = 0; i < 20; ++i) {
            stepwise = dragStencil(stepwise, mode, {7.0f, -3.0f});
        }
        const StencilPlacement once = dragStencil(start, mode, {140.0f, -60.0f});
        CHECK(stepwise.centre.x == Approx(once.centre.x));
        CHECK(stepwise.centre.y == Approx(once.centre.y));
        CHECK(stepwise.angle == Approx(once.angle).margin(1e-3));
        CHECK(stepwise.scale == Approx(once.scale).epsilon(1e-5));
    }
}

TEST_CASE("Stencil: fit shows the whole image centred", "[stencil]") {
    const StencilPlacement wide = fitStencil(1000, 500, {800.0f, 600.0f});
    CHECK(wide.centre == Vec2{400.0f, 300.0f});
    CHECK(wide.scale == Approx(0.8f));
    CHECK(wide.angle == 0.0f);
    CHECK(fitStencil(100, 300, {800.0f, 600.0f}).scale == Approx(2.0f));
}

TEST_CASE("Stencil options JSON: round-trip and rejections", "[stencil][json]") {
    StencilOptions edited;
    edited.enabled = true;
    edited.image = "Rocks";
    edited.opacity = 0.35f;
    edited.invert = true;
    edited.tile = true;
    std::string error;
    for (const StencilOptions& options : {StencilOptions{}, edited}) {
        StencilOptions back;
        back.opacity = 0.9f;
        REQUIRE(readStencilOptions(toJson(options), back, error));
        CHECK(back == options);
    }
    StencilOptions options;
    // A preset written while "Lock to camera" was stored (M3 slice 2) still loads.
    REQUIRE(
        readStencilOptions(*json::parse(R"({"tile": true, "lockToCamera": true})", error), options, error));
    CHECK(options.tile);
    CHECK_FALSE(readStencilOptions(*json::parse(R"({"opacity": 1.5})", error), options, error));
    CHECK_THAT(error, ContainsSubstring("\"opacity\" must be from 0 to 1"));
    CHECK_FALSE(readStencilOptions(*json::parse(R"({"tile": 1})", error), options, error));
    CHECK_THAT(error, ContainsSubstring("\"tile\" must be true or false"));
}
