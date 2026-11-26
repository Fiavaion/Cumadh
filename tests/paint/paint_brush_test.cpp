// The paint operators: Paint Brush opacity capping against Airbrush flow, Paint Erase,
// Dry Brush, Clone and Projection (paint/ops/, MUDBOX_PARITY §9; ADR-019).

#include "paint/paint_stroke.h"
#include "paint_test_support.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

namespace cumadh::paint {
namespace {

using test::makeFixture;
using test::makePlane;
using test::texelOf;

constexpr int kSide = 512;

// Full weight everywhere inside the dab, so a texel's weight is the dab's strength.
sculpt::FalloffCurve flatFalloff() { return sculpt::findFalloffPreset("flat")->curve; }

PaintSettings settingsFor(PaintBrushKind brush) {
    PaintSettings settings;
    settings.brush = brush;
    settings.preset = defaultPaintPreset(brush);
    settings.preset.falloff = flatFalloff();
    settings.colour = {1.0f, 0.0f, 0.0f, 1.0f};
    return settings;
}

struct Dab {
    Vec3 centre;
    float radius;
    float strength;
};

// One stroke of world dabs; true if it changed anything.
bool stroke(ChannelStack& stack, uint32_t layer, const test::PaintFixture& fixture,
            const PaintSettings& settings, std::initializer_list<Dab> dabs,
            const Camera& camera = test::planeCamera()) {
    PaintStroke s(stack, layer, fixture.mesh, *fixture.bvh, fixture.coverage, settings, camera);
    REQUIRE(s.begin());
    for (const Dab& dab : dabs) {
        s.applyWorldDab(dab.centre, dab.radius, dab.strength, {512.0f, 512.0f});
    }
    return s.finish("stroke") != nullptr;
}

const Vec3 kMiddle{0.5f, 0.5f, 0.0f};

TEST_CASE("Paint Brush caps a stroke at its opacity while the Airbrush builds up", "[paint][brushes]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    const uint32_t paint = stack.addLayer("paint");
    const uint32_t air = stack.addLayer("air");
    const std::initializer_list<Dab> fiveDabs = {{kMiddle, 0.1f, 0.4f},
                                                 {kMiddle, 0.1f, 0.4f},
                                                 {kMiddle, 0.1f, 0.4f},
                                                 {kMiddle, 0.1f, 0.4f},
                                                 {kMiddle, 0.1f, 0.4f}};
    REQUIRE(stroke(stack, paint, *fixture, settingsFor(PaintBrushKind::Paint), fiveDabs));
    REQUIRE(stroke(stack, air, *fixture, settingsFor(PaintBrushKind::Airbrush), fiveDabs));
    // Paint: the strongest dab's weight, 0.4, however many overlap.
    CHECK(texelOf(stack, paint, 256, 256).a == Catch::Approx(0.4f).margin(1e-6));
    // Airbrush: 1 - (1 - 0.4)^5 after five dabs.
    CHECK(texelOf(stack, air, 256, 256).a == Catch::Approx(1.0 - std::pow(0.6, 5)).margin(1e-5));
    // A weaker later dab does not lower a capped stroke, and a second stroke builds on the first.
    REQUIRE(stroke(stack, paint, *fixture, settingsFor(PaintBrushKind::Paint),
                   {{kMiddle, 0.1f, 0.4f}, {kMiddle, 0.1f, 0.1f}}));
    CHECK(texelOf(stack, paint, 256, 256).a == Catch::Approx(1.0 - 0.6 * 0.6).margin(1e-6));
    CHECK(texelOf(stack, paint, 256, 256).r == Catch::Approx(1.0f));
}

TEST_CASE("Paint Brush rebuilds each texel from the stroke's start as its dabs grow", "[paint][brushes]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    const uint32_t paint = stack.addLayer("paint");
    const uint32_t air = stack.addLayer("air");
    // Weights 0.2 then 0.4: the Paint Brush ends at 0.4 (not 0.2 + 0.4 x 0.8), the
    // Airbrush at 0.2 + 0.4 x 0.8 = 0.52.
    REQUIRE(stroke(stack, paint, *fixture, settingsFor(PaintBrushKind::Paint),
                   {{kMiddle, 0.1f, 0.2f}, {kMiddle, 0.1f, 0.4f}}));
    REQUIRE(stroke(stack, air, *fixture, settingsFor(PaintBrushKind::Airbrush),
                   {{kMiddle, 0.1f, 0.2f}, {kMiddle, 0.1f, 0.4f}}));
    CHECK(texelOf(stack, paint, 256, 256).a == Catch::Approx(0.4f).margin(1e-6));
    CHECK(texelOf(stack, air, 256, 256).a == Catch::Approx(0.52f).margin(1e-6));
}

TEST_CASE("Paint Erase removes paint down to the stroke's strength", "[paint][brushes]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    const uint32_t layer = stack.addLayer("paint");
    REQUIRE(stroke(stack, layer, *fixture, settingsFor(PaintBrushKind::Paint), {{kMiddle, 0.2f, 1.0f}}));
    REQUIRE(stroke(stack, layer, *fixture, settingsFor(PaintBrushKind::Eraser),
                   {{kMiddle, 0.1f, 0.5f}, {kMiddle, 0.1f, 0.5f}}));
    const Rgba erased = texelOf(stack, layer, 256, 256);
    CHECK(erased.a == Catch::Approx(0.5f));
    CHECK(erased.r == 1.0f);                               // the colour is kept
    CHECK(texelOf(stack, layer, 256 + 80, 256).a == 1.0f); // outside the eraser
}

TEST_CASE("Dry Brush paints the raised plateau and not the flat ground around it", "[paint][brushes]") {
    const auto bump = [](float x, float y) { return std::hypot(x - 0.5f, y - 0.5f) < 0.1f ? 0.05f : 0.0f; };
    const auto fixture = makeFixture(makePlane(64, {}, bump), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    const uint32_t dry = stack.addLayer("dry");
    const uint32_t wet = stack.addLayer("wet");
    const Dab dab{{0.5f, 0.5f, 0.05f}, 0.3f, 1.0f};
    REQUIRE(stroke(stack, dry, *fixture, settingsFor(PaintBrushKind::DryBrush), {dab}));
    REQUIRE(stroke(stack, wet, *fixture, settingsFor(PaintBrushKind::Paint), {dab}));
    // The plateau's top (world 0.5, 0.5) is texel (256, 256); flat ground at world
    // (0.7, 0.5) is texel (358, 255), inside the dab.
    CHECK(texelOf(stack, dry, 256, 256).a == Catch::Approx(1.0f));
    CHECK(texelOf(stack, dry, 358, 255).a == 0.0f);
    CHECK(texelOf(stack, wet, 358, 255).a == 1.0f);
}

// A pattern of 8-bit sRGB codes in the texels of X < 128 (u < 0.25), opaque.
void paintPattern(ChannelStack& stack, uint32_t layer) {
    TiledTexture& texels = stack.layer(layer)->texels;
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < 128; ++x) {
            const TileKey key{1001,
                              static_cast<uint32_t>((y / kTileSide) * texels.tilesPerSide() + x / kTileSide)};
            texels.obtain(key).store((y % kTileSide) * kTileSide + x % kTileSide,
                                     {srgbCodeToLinear(static_cast<uint8_t>(x * 2)),
                                      srgbCodeToLinear(static_cast<uint8_t>(y % 256)),
                                      srgbCodeToLinear(static_cast<uint8_t>((x + y) % 256)), 1.0f});
        }
    }
}

TEST_CASE("Clone copies the texels at its UV offset bit for bit", "[paint][brushes]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide); // 8-bit sRGB
    const uint32_t layer = stack.addLayer("paint");
    paintPattern(stack, layer);
    PaintSettings settings = settingsFor(PaintBrushKind::Clone);
    settings.cloneOffset = {-0.25f, 0.0f}; // 128 texels to the left
    const Vec3 centre{0.375f, 0.5f, 0.0f}; // texel X 192
    const float radius = 0.1f;
    REQUIRE(stroke(stack, layer, *fixture, settings, {{centre, radius, 1.0f}}));
    int compared = 0;
    for (int y = 200; y < 312; ++y) {
        for (int x = 128; x < 256; ++x) {
            const Vec3 p{(static_cast<float>(x) + 0.5f) / kSide,
                         1.0f - (static_cast<float>(y) + 0.5f) / kSide, 0.0f};
            if (length(p - centre) > radius - 1e-3f) {
                continue;
            }
            ++compared;
            REQUIRE(texelOf(stack, layer, x, y) == texelOf(stack, layer, x - 128, y));
        }
    }
    CHECK(compared > 5000);
}

TEST_CASE("Clone copies the layer as it was when the stroke began", "[paint][brushes]") {
    // Small faces (8 texels), so each dab's tiles are only those under it.
    const auto fixture = makeFixture(makePlane(64), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide);
    const uint32_t layer = stack.addLayer("paint");
    paintPattern(stack, layer);
    PaintSettings settings = settingsFor(PaintBrushKind::Clone);
    settings.cloneOffset = {-70.0f / kSide, 0.0f}; // 70 texels to the left
    // The first dab (X 119-181) copies the pattern from X 49-111. The second (X 209-271)
    // reads X 139-201, part of which the first dab has just painted; it copies what was
    // there when the stroke began (nothing), not the fresh paint. Its source tile (X
    // 128-191) is first read by the second dab, after the first one wrote it.
    REQUIRE(
        stroke(stack, layer, *fixture, settings,
               {{{150.5f / kSide, 0.5f, 0.0f}, 0.06f, 1.0f}, {{240.5f / kSide, 0.5f, 0.0f}, 0.06f, 1.0f}}));
    CHECK(texelOf(stack, layer, 150, 255).a == 1.0f);
    CHECK(texelOf(stack, layer, 150, 255) == texelOf(stack, layer, 80, 255));
    CHECK(texelOf(stack, layer, 166, 255).a == 1.0f); // painted by the first dab
    CHECK(texelOf(stack, layer, 236, 255).a == 0.0f); // its source X 166 was empty
}

// An image of four solid quadrants: red top left, green top right, blue bottom left,
// white bottom right (float, linear).
std::shared_ptr<const ProjectionImage> quadrants() {
    std::string error;
    std::optional<Image> image = Image::create(64, 64, 4, PixelType::Float32, error);
    REQUIRE(image);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const bool right = x >= 32;
            const bool bottom = y >= 32;
            const Rgba c = !bottom ? (right ? Rgba{0, 1, 0, 1} : Rgba{1, 0, 0, 1})
                                   : (right ? Rgba{1, 1, 1, 1} : Rgba{0, 0, 1, 1});
            image->setSample(x, y, 0, c.r);
            image->setSample(x, y, 1, c.g);
            image->setSample(x, y, 2, c.b);
            image->setSample(x, y, 3, c.a);
        }
    }
    return ProjectionImage::fromImage(*image);
}

Camera orthographicCamera() {
    Camera camera = test::planeCamera();
    camera.projection = ProjectionMode::Orthographic;
    return camera;
}

TEST_CASE("Projection lays the screen image onto the surface through the camera", "[paint][brushes]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    const uint32_t layer = stack.addLayer("paint");
    PaintSettings settings = settingsFor(PaintBrushKind::Projection);
    settings.projection = quadrants();
    settings.projectionPlacement.centre = {256.0f, 256.0f};
    settings.projectionPlacement.scale = 8.0f; // 64 x 8 = the whole 512-pixel viewport
    REQUIRE(stroke(stack, layer, *fixture, settings, {{kMiddle, 0.3f, 1.0f}}, orthographicCamera()));
    // World (x, y) is texel (x 512, (1 - y) 512); screen up is world +y.
    CHECK(texelOf(stack, layer, 205, 205) == Rgba{1, 0, 0, 1}); // world (0.4, 0.6): top left
    CHECK(texelOf(stack, layer, 307, 205) == Rgba{0, 1, 0, 1}); // (0.6, 0.6): top right
    CHECK(texelOf(stack, layer, 205, 307) == Rgba{0, 0, 1, 1}); // (0.4, 0.4): bottom left
    CHECK(texelOf(stack, layer, 307, 307) == Rgba{1, 1, 1, 1}); // (0.6, 0.4): bottom right
}

TEST_CASE("Projection does not paint surface facing away from the camera", "[paint][brushes]") {
    Mesh mesh = makePlane(8);
    for (const Face& face : mesh.faces) { // turn every face over
        std::reverse(mesh.corners.begin() + face.firstCorner,
                     mesh.corners.begin() + face.firstCorner + face.cornerCount);
        std::reverse(mesh.uvs.begin() + face.firstCorner,
                     mesh.uvs.begin() + face.firstCorner + face.cornerCount);
    }
    const auto fixture = makeFixture(std::move(mesh), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    const uint32_t layer = stack.addLayer("paint");
    PaintSettings settings = settingsFor(PaintBrushKind::Projection);
    settings.projection = quadrants();
    settings.projectionPlacement.centre = {256.0f, 256.0f};
    settings.projectionPlacement.scale = 8.0f;
    CHECK_FALSE(stroke(stack, layer, *fixture, settings, {{kMiddle, 0.3f, 1.0f}}, orthographicCamera()));
    CHECK(stack.layer(layer)->texels.keys().empty());
}

TEST_CASE("A stroke refuses a locked or hidden layer and a mesh without UVs", "[paint][brushes]") {
    const auto fixture = makeFixture(makePlane(4), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide);
    const uint32_t layer = stack.addLayer("paint");
    stack.setLocked(layer, true);
    PaintStroke locked(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, PaintSettings{},
                       test::planeCamera());
    CHECK_FALSE(locked.begin());
    stack.setLocked(layer, false);
    stack.setVisible(layer, false);
    PaintStroke hidden(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, PaintSettings{},
                       test::planeCamera());
    CHECK_FALSE(hidden.begin());
    stack.setVisible(layer, true);
    Mesh bare = fixture->mesh;
    bare.uvs.clear();
    PaintStroke noUvs(stack, layer, bare, *fixture->bvh, fixture->coverage, PaintSettings{},
                      test::planeCamera());
    CHECK_FALSE(noUvs.begin());
}

} // namespace
} // namespace cumadh::paint
