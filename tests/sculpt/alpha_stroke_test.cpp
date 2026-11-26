// Stamps and stencils in the stroke engine (MUDBOX_PARITY §5; ARCHITECTURE §3
// "w = falloff x stamp(uv) x pressure x (1 - freeze)"; sculpt/dab_alpha.h): what a
// stamp or a stencil does to a stroke's weights, determinism, the stencil's camera
// projection, the stamp's own spacing, mirrored stamps, and two golden strokes.
//
// Golden fixtures (the brushes' format, sculpt/stroke_fixture.h, same tolerance as
// brush_golden_test.cpp): tests/golden/brush_sculpt_stamp.json (Sculpt with the "Scales"
// stamp following the stroke, every randomize option on) and
// tests/golden/brush_sculpt_stencil.json (Sculpt through the tiled "Noise" stencil,
// turned and scaled). Rewritten only by `python tools/regen_golden.py brushes`.

#include "../core/mesh/mirror_test_meshes.h"
#include "alpha_test_support.h"
#include "core/mesh/mesh.h"
#include "core/scene/navigation.h"
#include "sculpt/freeze_stroke.h"
#include "sculpt/ops/brush_op.h"
#include "sculpt/stroke_engine.h"
#include "sculpt/stroke_fixture.h"
#include "sculpt_test_support.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;

namespace {

constexpr float kTolerance = 1e-5f; // as brush_golden_test.cpp
constexpr Vec2 kClick{400.0f, 300.0f};

StrokeSettings settingsFor(BrushKind kind) {
    StrokeSettings settings;
    settings.brush = kind;
    settings.preset = defaultBrushPreset(kind);
    settings.preset.stamp = StampOptions{}; // no stamp unless a test gives one
    return settings;
}

std::vector<Vec3> strokeResult(const StrokeSettings& settings,
                               const std::vector<input::PointerSample>& samples, uint32_t levels = 3,
                               const Camera& camera = sphereCamera(), StrokeStats* stats = nullptr) {
    MultiresMesh mesh = goldenSphere(levels);
    StrokeEngine engine(mesh, settings, camera);
    REQUIRE(engine.begin());
    for (const input::PointerSample& sample : samples) {
        engine.add(sample, kViewport);
    }
    engine.finish("test");
    if (stats != nullptr) {
        *stats = engine.stats();
    }
    return mesh.active().positions;
}

bool sameBits(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0;
}

std::vector<uint32_t> movedSet(const std::vector<Vec3>& before, const std::vector<Vec3>& after) {
    std::vector<uint32_t> moved;
    for (const MovedVertex& m : movedVertices(before, after)) {
        moved.push_back(m.vertex);
    }
    return moved;
}

std::vector<input::PointerSample> click() { return {penAt(0.0, kClick, 1.0f)}; }

std::vector<input::PointerSample> ridgeStroke() {
    return curvedStroke(Vec2{330.0f, 250.0f}, Vec2{420.0f, 210.0f}, Vec2{480.0f, 340.0f}, 60);
}

// ---- Golden fixtures ------------------------------------------------------------------

std::filesystem::path goldenPath(const char* name) { return std::filesystem::path(CUMADH_GOLDEN_DIR) / name; }

StrokeFixture defaultStampFixture() {
    StrokeFixture fixture;
    fixture.meshPath = "tests/data/quad_sphere.obj";
    fixture.level = 3;
    fixture.camera = sphereCamera();
    fixture.viewport = kViewport;
    fixture.settings = settingsFor(BrushKind::Sculpt);
    BrushPreset& preset = fixture.settings.preset;
    preset.name = "Sculpt Scales";
    preset.size = 30.0f;
    preset.stamp.enabled = true;
    preset.stamp.image = "Scales";
    preset.stamp.rotation = StampRotation::FollowStroke;
    preset.stamp.scale = 1.2f;
    preset.stamp.randomRotation = 20.0f;
    preset.stamp.randomScale = 0.2f;
    preset.stamp.randomStrength = 0.3f;
    preset.stamp.fade = 0.25f;
    fixture.samples = ridgeStroke();
    return fixture;
}

StrokeFixture defaultStencilFixture() {
    StrokeFixture fixture;
    fixture.meshPath = "tests/data/quad_sphere.obj";
    fixture.level = 3;
    fixture.camera = sphereCamera();
    fixture.viewport = kViewport;
    fixture.settings = settingsFor(BrushKind::Sculpt);
    fixture.settings.preset.size = 30.0f;
    StrokeStencil& stencil = fixture.settings.stencil;
    stencil.options.enabled = true;
    stencil.options.image = "Noise";
    stencil.options.tile = true;
    stencil.placement.centre = Vec2{420.0f, 280.0f};
    stencil.placement.angle = 30.0f;
    stencil.placement.scale = 0.6f;
    fixture.samples = ridgeStroke();
    return fixture;
}

StrokeFixture loadGolden(const char* name) {
    std::string error;
    std::optional<StrokeFixture> fixture = parseStrokeFixture(readText(goldenPath(name)), error);
    INFO(name << ": " << error);
    REQUIRE(fixture.has_value());
    resolveGoldenAlphas(*fixture);
    return *fixture;
}

void checkGolden(const char* name) {
    const StrokeFixture fixture = loadGolden(name);
    MultiresMesh mesh = goldenSphere(fixture.level);
    const std::vector<Vec3> before = mesh.active().positions;
    REQUIRE(replayStroke(mesh, fixture) != nullptr);
    std::vector<Vec3> expected = before;
    for (const MovedVertex& m : fixture.moved) {
        REQUIRE(m.vertex < expected.size());
        expected[m.vertex] = m.position;
    }
    CHECK(fixture.moved.size() > 100);
    float worst = 0.0f;
    for (std::size_t v = 0; v < expected.size(); ++v) {
        const Vec3 d = mesh.active().positions[v] - expected[v];
        worst = std::fmax(worst, std::fmax(std::fabs(d.x), std::fmax(std::fabs(d.y), std::fabs(d.z))));
    }
    INFO("largest difference " << worst);
    CHECK(worst <= kTolerance);
}

void regenerate(const char* name, StrokeFixture fixture) {
    resolveGoldenAlphas(fixture);
    MultiresMesh mesh = goldenSphere(fixture.level);
    const std::vector<Vec3> before = mesh.active().positions;
    REQUIRE(replayStroke(mesh, fixture) != nullptr);
    fixture.moved = movedVertices(before, mesh.active().positions);
    std::ofstream file(goldenPath(name), std::ios::binary | std::ios::trunc);
    REQUIRE(file);
    file << writeStrokeFixture(fixture);
    REQUIRE(file.good());
    std::cout << "wrote " << fixture.moved.size() << " moved vertices to " << goldenPath(name).string()
              << '\n';
}

} // namespace

TEST_CASE("Golden stamped stroke: Sculpt with the Scales stamp leaves the stored positions",
          "[sculpt][golden][stamp]") {
    const StrokeFixture fixture = loadGolden("brush_sculpt_stamp.json");
    CHECK(fixture.settings.preset.stamp.enabled);
    CHECK(fixture.settings.stampImage != nullptr);
    checkGolden("brush_sculpt_stamp.json");
}

TEST_CASE("Golden stencilled stroke: Sculpt through the tiled Noise stencil leaves the stored positions",
          "[sculpt][golden][stencil]") {
    const StrokeFixture fixture = loadGolden("brush_sculpt_stencil.json");
    CHECK(fixture.settings.stencil.active());
    checkGolden("brush_sculpt_stencil.json");
}

// Hidden ("[.]"): runs only when named, by tools/regen_golden.py brushes. Existing files
// keep their inputs.
TEST_CASE("Regenerate the golden stamped and stencilled stroke fixtures", "[.][regen-golden-brushes]") {
    for (const auto& [name, fallback] : {std::pair{"brush_sculpt_stamp.json", &defaultStampFixture},
                                         std::pair{"brush_sculpt_stencil.json", &defaultStencilFixture}}) {
        StrokeFixture fixture = fallback();
        if (std::filesystem::exists(goldenPath(name))) {
            std::string error;
            std::optional<StrokeFixture> stored = parseStrokeFixture(readText(goldenPath(name)), error);
            REQUIRE(stored.has_value());
            fixture = std::move(*stored);
        }
        regenerate(name, std::move(fixture));
    }
}

// ---- Stamps ---------------------------------------------------------------------------

TEST_CASE("A stamp multiplies each vertex's weight by the alpha under it", "[sculpt][stamp]") {
    const std::vector<Vec3> before = goldenSphere(3).active().positions;
    StrokeSettings plain = settingsFor(BrushKind::Sculpt);
    plain.preset.size = 40.0f;
    const std::vector<Vec3> unstamped = strokeResult(plain, click());

    StrokeSettings stamped = plain;
    stamped.preset.stamp.enabled = true;
    stamped.preset.stamp.scale = 1.5f; // the square covers the whole dab

    SECTION("a white stamp changes nothing") {
        stamped.stampImage = makeAlpha(16, 16, [](int, int) { return 255; });
        CHECK(sameBits(strokeResult(stamped, click()), unstamped));
    }
    SECTION("a black stamp moves nothing") {
        stamped.stampImage = makeAlpha(16, 16, [](int, int) { return 0; });
        CHECK(movedSet(before, strokeResult(stamped, click())).empty());
    }
    SECTION("the right half of the image raises only the right half of the dab") {
        // At angle 0 the image's +u axis is the camera's right axis projected onto the
        // dab's plane (stamp.h), so on screen the dab's right half moves.
        stamped.stampImage = makeAlpha(64, 64, [](int x, int) { return x >= 32 ? 255 : 0; });
        const std::vector<Vec3> after = strokeResult(stamped, click());
        const std::vector<uint32_t> moved = movedSet(before, after);
        const std::vector<uint32_t> all = movedSet(before, unstamped);
        REQUIRE(moved.size() > 20);
        CHECK(moved.size() < all.size() * 3 / 4);
        const PixelProjection project(sphereCamera(), kViewport);
        for (const uint32_t v : moved) {
            CHECK(project(before[v])->x > kClick.x - 1.5f);
        }
        // And where the image is white the weights are the plain ones: the far right of
        // the dab moved exactly as without a stamp.
        std::size_t same = 0;
        for (const uint32_t v : moved) {
            same += std::memcmp(&after[v], &unstamped[v], sizeof(Vec3)) == 0 ? 1 : 0;
        }
        CHECK(same > moved.size() / 3);
    }
    SECTION("invert swaps the halves") {
        stamped.stampImage = makeAlpha(64, 64, [](int x, int) { return x >= 32 ? 255 : 0; });
        stamped.preset.stamp.invert = true;
        const PixelProjection project(sphereCamera(), kViewport);
        const std::vector<uint32_t> moved = movedSet(before, strokeResult(stamped, click()));
        REQUIRE(moved.size() > 20);
        for (const uint32_t v : moved) {
            CHECK(project(before[v])->x < kClick.x + 1.5f);
        }
    }
}

TEST_CASE("Stamped strokes are deterministic and their jitter is seeded by the stroke's start",
          "[sculpt][stamp]") {
    StrokeSettings settings = settingsFor(BrushKind::Sculpt);
    settings.preset.stamp.enabled = true;
    settings.preset.stamp.rotation = StampRotation::Random;
    settings.preset.stamp.randomScale = 0.5f;
    settings.preset.stamp.randomStrength = 0.5f;
    settings.stampImage = makeAlpha(32, 32, [](int x, int y) { return (x * 7 + y * 3) % 256; });
    const std::vector<Vec3> first = strokeResult(settings, ridgeStroke());
    CHECK(sameBits(strokeResult(settings, ridgeStroke()), first)); // the same bits again

    // Starting the same path a millisecond later reseeds the jitter: other weights.
    std::vector<input::PointerSample> later = ridgeStroke();
    for (input::PointerSample& sample : later) {
        sample.timeSeconds += 0.001;
    }
    CHECK_FALSE(sameBits(strokeResult(settings, later), first));
    // Without any random option the start time does not matter.
    settings.preset.stamp.rotation = StampRotation::Fixed;
    settings.preset.stamp.randomScale = 0.0f;
    settings.preset.stamp.randomStrength = 0.0f;
    CHECK(sameBits(strokeResult(settings, later), strokeResult(settings, ridgeStroke())));
}

TEST_CASE("A stamp's own spacing replaces the brush's while the stamp is in use", "[sculpt][stamp]") {
    StrokeSettings settings = settingsFor(BrushKind::Sculpt);
    settings.preset.spacing = 0.1f;
    settings.preset.stamp.spacing = 1.0f;
    settings.preset.stamp.overrideSpacing = true;
    settings.stampImage = makeAlpha(4, 4, [](int, int) { return 255; });
    StrokeStats brushSpacing;
    strokeResult(settings, ridgeStroke(), 2, sphereCamera(), &brushSpacing); // the stamp is off
    settings.preset.stamp.enabled = true;
    StrokeStats stampSpacing;
    strokeResult(settings, ridgeStroke(), 2, sphereCamera(), &stampSpacing);
    INFO(brushSpacing.dabs << " dabs at the brush's spacing, " << stampSpacing.dabs << " at the stamp's");
    CHECK(stampSpacing.dabs > 2);
    CHECK(stampSpacing.dabs * 6 < brushSpacing.dabs); // ten times the spacing, about a tenth of the dabs
    settings.preset.stamp.overrideSpacing = false;
    StrokeStats noOverride;
    strokeResult(settings, ridgeStroke(), 2, sphereCamera(), &noOverride);
    CHECK(noOverride.dabs == brushSpacing.dabs);
}

TEST_CASE("A mirrored stamped dab presses the mirror image of its primary", "[sculpt][stamp][symmetry]") {
    StrokeSettings settings = settingsFor(BrushKind::Sculpt);
    settings.preset.size = 40.0f;
    settings.preset.stamp.enabled = true;
    settings.preset.stamp.rotation = StampRotation::Random; // both copies take the same draws
    settings.preset.stamp.randomScale = 0.3f;
    settings.stampImage = makeAlpha(64, 64, [](int x, int y) { return x >= 32 || y < 16 ? 255 : 0; });
    settings.symmetry.mode = SymmetryMode::World;
    settings.symmetry.plane = MirrorPlane{Vec3{}, SymmetryAxis::X};
    const std::vector<Vec3> before = goldenSphere(3).active().positions;
    const std::vector<Vec3> after = strokeResult(settings, {penAt(0.0, Vec2{470.0f, 300.0f}, 1.0f)});
    const std::vector<uint32_t> pair = cumadh::test::geometricMirror(before, 0, 1e-4f);
    std::size_t moved = 0;
    float asymmetry = 0.0f;
    for (std::size_t v = 0; v < after.size(); ++v) {
        REQUIRE(pair[v] != cumadh::test::kUnpaired);
        const Vec3 d = after[v] - before[v];
        const Vec3 partner = after[pair[v]] - before[pair[v]];
        moved += length(d) > 0.0f ? 1 : 0;
        asymmetry = std::fmax(asymmetry, length(Vec3{-d.x, d.y, d.z} - partner));
    }
    CHECK(moved > 40);
    INFO("largest asymmetry " << asymmetry);
    CHECK(asymmetry <= 1e-5f);
}

TEST_CASE("A latching brush keeps the stamp it latched with", "[sculpt][stamp]") {
    StrokeSettings settings = settingsFor(BrushKind::Grab);
    settings.preset.stamp.enabled = true;
    settings.preset.stamp.scale = 1.5f;
    settings.stampImage = makeAlpha(64, 64, [](int x, int) { return x >= 32 ? 255 : 0; });
    std::vector<input::PointerSample> drag;
    for (int i = 0; i <= 20; ++i) {
        drag.push_back(penAt(0.005 * i, Vec2{400.0f, 300.0f - 2.0f * i}, 1.0f));
    }
    const std::vector<Vec3> before = goldenSphere(3).active().positions;
    const std::vector<uint32_t> moved = movedSet(before, strokeResult(settings, drag));
    REQUIRE(moved.size() > 20);
    const PixelProjection project(sphereCamera(), kViewport);
    for (const uint32_t v : moved) {
        CHECK(project(before[v])->x > 400.0f - 1.5f);
    }
}

// ---- Stencils -------------------------------------------------------------------------

TEST_CASE("A stencil modulates every brush by its value at each vertex's projected pixel",
          "[sculpt][stencil]") {
    const ProjectionMode projection = GENERATE(ProjectionMode::Perspective, ProjectionMode::Orthographic);
    const BrushKind kind = GENERATE(BrushKind::Sculpt, BrushKind::Bulge, BrushKind::Grab);
    INFO("brush " << brushId(kind) << (projection == ProjectionMode::Orthographic ? ", orthographic" : ""));
    Camera camera = sphereCamera();
    camera.projection = projection;
    StrokeSettings settings = settingsFor(kind);
    settings.preset.size = 40.0f;
    std::vector<input::PointerSample> samples = click();
    if (kind == BrushKind::Grab) {
        for (int i = 1; i <= 10; ++i) {
            samples.push_back(penAt(0.005 * i, kClick + Vec2{0.0f, -3.0f * i}, 1.0f));
        }
    }
    const std::vector<Vec3> before = goldenSphere(3).active().positions;
    const std::vector<Vec3> plain = strokeResult(settings, samples, 3, camera);

    // A viewport-sized stencil, white left of x = 400, one image pixel per screen pixel.
    settings.stencil.image = makeAlpha(800, 600, [](int x, int) { return x < 400 ? 255 : 0; });
    settings.stencil.options.enabled = true;
    settings.stencil.placement.centre = Vec2{400.0f, 300.0f};
    const std::vector<Vec3> stencilled = strokeResult(settings, samples, 3, camera);
    const std::vector<uint32_t> moved = movedSet(before, stencilled);
    REQUIRE(moved.size() > 20);
    CHECK(moved.size() < movedSet(before, plain).size() * 3 / 4);
    const PixelProjection project(camera, kViewport);
    for (const uint32_t v : moved) {
        CHECK(project(before[v])->x < 400.0f + 1.0f);
    }

    // Opacity 0 turns it off; so does a stencil that is not enabled (hidden).
    settings.stencil.options.opacity = 0.0f;
    CHECK(sameBits(strokeResult(settings, samples, 3, camera), plain));
    settings.stencil.options.opacity = 1.0f;
    settings.stencil.options.enabled = false;
    CHECK(sameBits(strokeResult(settings, samples, 3, camera), plain));
}

TEST_CASE("A stencil moved on screen selects other vertices: it is projected through the camera",
          "[sculpt][stencil]") {
    StrokeSettings settings = settingsFor(BrushKind::Sculpt);
    settings.preset.size = 40.0f;
    settings.stencil.image = makeAlpha(800, 600, [](int x, int) { return x < 400 ? 255 : 0; });
    settings.stencil.options.enabled = true;
    settings.stencil.placement.centre = Vec2{400.0f, 300.0f};
    const std::vector<Vec3> before = goldenSphere(3).active().positions;
    const std::vector<uint32_t> left = movedSet(before, strokeResult(settings, click()));
    // Turned half a revolution, the white half lies right of x = 400.
    settings.stencil.placement.angle = 180.0f;
    const std::vector<uint32_t> right = movedSet(before, strokeResult(settings, click()));
    REQUIRE(left.size() > 20);
    REQUIRE(right.size() > 20);
    const PixelProjection project(sphereCamera(), kViewport);
    for (const uint32_t v : right) {
        CHECK(project(before[v])->x > 400.0f - 1.0f);
    }
}

// TD-008: the Freeze brush (sculpt/freeze_stroke.h) is modulated like every other brush.
TEST_CASE("A stencil and a stamp shape a Freeze stroke", "[sculpt][stencil][stamp][freeze]") {
    const auto freezeWith = [](const StrokeSettings& settings) {
        MultiresMesh mesh = goldenSphere(3);
        FreezeStroke stroke(mesh, settings, sphereCamera());
        REQUIRE(stroke.begin());
        stroke.add(penAt(0.0, kClick, 1.0f), kViewport);
        stroke.finish("freeze");
        std::vector<uint32_t> frozen;
        const Mesh& level = mesh.active();
        for (uint32_t v = 0; v < level.positions.size(); ++v) {
            if (freezeAt(level, v) > 0.0f) {
                frozen.push_back(v);
            }
        }
        return frozen;
    };
    const std::vector<Vec3> before = goldenSphere(3).active().positions;
    const PixelProjection project(sphereCamera(), kViewport);
    StrokeSettings settings = settingsFor(BrushKind::Freeze);
    settings.preset.size = 40.0f;
    const std::size_t plain = freezeWith(settings).size();
    REQUIRE(plain > 20);

    StrokeSettings stencilled = settings; // white left of x = 400
    stencilled.stencil.image = makeAlpha(800, 600, [](int x, int) { return x < 400 ? 255 : 0; });
    stencilled.stencil.options.enabled = true;
    stencilled.stencil.placement.centre = Vec2{400.0f, 300.0f};
    const std::vector<uint32_t> left = freezeWith(stencilled);
    REQUIRE(left.size() > 10);
    CHECK(left.size() < plain * 3 / 4);
    for (const uint32_t v : left) {
        CHECK(project(before[v])->x < 400.0f + 1.0f);
    }

    StrokeSettings stamped = settings; // the right half of the image
    stamped.preset.stamp.enabled = true;
    stamped.preset.stamp.scale = 1.5f;
    stamped.stampImage = makeAlpha(64, 64, [](int x, int) { return x >= 32 ? 255 : 0; });
    const std::vector<uint32_t> right = freezeWith(stamped);
    REQUIRE(right.size() > 10);
    CHECK(right.size() < plain * 3 / 4);
    for (const uint32_t v : right) {
        CHECK(project(before[v])->x > 400.0f - 1.5f);
    }
}
