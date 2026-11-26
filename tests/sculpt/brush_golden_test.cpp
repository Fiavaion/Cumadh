// Golden tests of the brushes (PRD M2: "Each brush has a golden-image test: fixed stroke
// on a fixed sphere at level 3 matches reference within tolerance"; PRD §7).
//
// Each brush has a fixture, tests/golden/brush_<id>.json (sculpt/stroke_fixture.h): a
// recorded pen stroke, the camera and viewport it was drawn in, the brush's default
// preset, and the positions of every level-3 vertex the stroke moved on
// tests/data/quad_sphere.obj (radius 1, 1536 quads; level 3 has 98 304). The test
// replays the stroke through the StrokeEngine and compares every vertex of the level:
// the moved ones against the stored positions, the others against the unsculpted
// level.
//
// Tolerance: kTolerance world units per coordinate, a thousandth of a level-3 edge.
// cumadh_core and cumadh_sculpt compile without floating-point contraction, so on one
// platform the result is bit-exact (the test also checks that); across platforms the C
// libraries' std::tan (world radius) and std::hypot (the stroke sampler's path length)
// may round differently by an ulp, which moves weights and so positions by about 1e-7.
// A behaviour change moves them by the brush's own scale: the largest moves are about
// 5e-3 for Sculpt, 1.8e-4 for Smooth (an umbrella step on an unsculpted sphere only
// shrinks it by its curvature) and 0.2 for Grab.
//
// The fixtures are rewritten only by `python tools/regen_golden.py brushes`, which runs
// the hidden test below (keeping each file's inputs, recomputing "moved"); the diff
// must be reviewed and the brushes looked at (`cumadh --golden-brushes` renders them)
// before it is committed. The image half of the golden test is `cumadh --golden-brushes`
// (ctest cumadh_golden_brushes, label gpu), which renders the same strokes and compares
// them with tests/golden/brush_<id>.png.

#include "alpha_test_support.h"
#include "core/mesh/mesh.h"
#include "sculpt/ops/brush_op.h"
#include "sculpt/stroke_fixture.h"
#include "sculpt_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;

namespace {

constexpr float kTolerance = 1e-5f;
constexpr uint32_t kGoldenLevel = 3; // PRD M2: "a fixed sphere at level 3"

std::filesystem::path fixturePath(BrushKind kind) {
    return std::filesystem::path(CUMADH_GOLDEN_DIR) / ("brush_" + std::string(brushId(kind)) + ".json");
}

// The inputs a new fixture starts from (regeneration keeps an existing file's inputs).
StrokeFixture defaultFixture(BrushKind kind) {
    StrokeFixture fixture;
    fixture.meshPath = "tests/data/quad_sphere.obj";
    fixture.level = kGoldenLevel;
    fixture.camera = sphereCamera();
    fixture.viewport = kViewport;
    fixture.settings.brush = kind;
    fixture.settings.preset = defaultBrushPreset(kind);
    const std::vector<input::PointerSample> ridgeStroke =
        curvedStroke(Vec2{330.0f, 250.0f}, Vec2{420.0f, 210.0f}, Vec2{480.0f, 340.0f}, 60);
    switch (kind) {
    case BrushKind::Fill:
        // Fill raises what lies below the dab's plane: fill the Knife's groove, along it.
        fixture.after = "brush_knife.json";
        fixture.samples = ridgeStroke;
        break;
    case BrushKind::Smooth:
    case BrushKind::Pinch:
    case BrushKind::Flatten:
    case BrushKind::Scrape:
    case BrushKind::Amplify:
    case BrushKind::Contrast:
        // Brushes that reshape relief work on the Sculpt ridge, along it.
        fixture.after = "brush_sculpt.json";
        fixture.samples = ridgeStroke;
        break;
    case BrushKind::Sculpt:
    case BrushKind::Foamy:
    case BrushKind::Spray:
    case BrushKind::Repeat:
    case BrushKind::Wax:
    case BrushKind::Knife:
    case BrushKind::Bulge: fixture.samples = ridgeStroke; break;
    case BrushKind::Imprint: // one click at the middle of the sphere's face
        fixture.samples.push_back(penAt(0.0, Vec2{400.0f, 300.0f}, 1.0f));
        break;
    case BrushKind::Grab:
        for (int i = 0; i <= 40; ++i) { // press inside the right silhouette, pull it outward
            fixture.samples.push_back(penAt(0.005 * i, Vec2{612.0f + 1.75f * i, 300.0f - 0.5f * i}, 1.0f));
        }
        break;
    case BrushKind::Smear:
        // Smear the Sculpt ridge sideways: press on its middle and drag across it.
        fixture.after = "brush_sculpt.json";
        for (int i = 0; i <= 40; ++i) {
            fixture.samples.push_back(penAt(0.005 * i, Vec2{412.0f + 0.5f * i, 252.0f - 0.85f * i}, 1.0f));
        }
        break;
    case BrushKind::Freeze: break; // no golden: it moves nothing
    }
    return fixture;
}

StrokeFixture loadFixture(BrushKind kind) {
    std::string error;
    std::optional<StrokeFixture> fixture = parseStrokeFixture(readText(fixturePath(kind)), error);
    INFO(fixturePath(kind).string() << ": " << error);
    REQUIRE(fixture.has_value());
    resolveGoldenAlphas(*fixture); // the stamp of Spray, Repeat and Imprint
    return *fixture;
}

// The fixture's sphere, with the stroke of the fixture it comes after already applied.
MultiresMesh fixtureMesh(const StrokeFixture& fixture) {
    REQUIRE(fixture.meshPath == "tests/data/quad_sphere.obj"); // the one goldenSphere loads
    MultiresMesh mesh = goldenSphere(fixture.level);
    REQUIRE(mesh.activeLevel() == fixture.level);
    if (!fixture.after.empty()) {
        std::string error;
        auto first =
            parseStrokeFixture(readText(std::filesystem::path(CUMADH_GOLDEN_DIR) / fixture.after), error);
        INFO(fixture.after << ": " << error);
        REQUIRE(first.has_value());
        resolveGoldenAlphas(*first);
        REQUIRE(replayStroke(mesh, *first) != nullptr);
    }
    return mesh;
}

} // namespace

TEST_CASE("Golden brushes: a fixed stroke on the level-3 sphere leaves the stored positions",
          "[sculpt][golden]") {
    for (std::size_t k = 0; k < kBrushKindCount; ++k) {
        const auto kind = static_cast<BrushKind>(k);
        if (kind == BrushKind::Freeze) {
            continue; // moves nothing: its tests are freeze_test.cpp's
        }
        INFO("brush " << brushId(kind));
        const StrokeFixture fixture = loadFixture(kind);
        CHECK(fixture.level == kGoldenLevel);
        CHECK(fixture.settings.brush == kind);
        CHECK(fixture.settings.preset == defaultBrushPreset(kind)); // §3 defaults
        MultiresMesh mesh = fixtureMesh(fixture);
        const std::vector<Vec3> before = mesh.active().positions;
        REQUIRE(replayStroke(mesh, fixture) != nullptr);
        const std::vector<Vec3>& after = mesh.active().positions;

        std::vector<Vec3> expected = before;
        float largestMove = 0.0f;
        for (const MovedVertex& m : fixture.moved) {
            REQUIRE(m.vertex < expected.size());
            largestMove = std::fmax(largestMove, length(m.position - before[m.vertex]));
            expected[m.vertex] = m.position;
        }
        CHECK(fixture.moved.size() > 100);       // the stroke did something
        CHECK(largestMove > 10.0f * kTolerance); // well above the tolerance
        float worst = 0.0f;
        uint32_t worstVertex = 0;
        for (std::size_t v = 0; v < after.size(); ++v) {
            const Vec3 d = after[v] - expected[v];
            const float error = std::fmax(std::fabs(d.x), std::fmax(std::fabs(d.y), std::fabs(d.z)));
            if (error > worst) {
                worst = error;
                worstVertex = static_cast<uint32_t>(v);
            }
        }
        INFO("largest difference " << worst << " at vertex " << worstVertex);
        CHECK(worst <= kTolerance);
    }
}

// Hidden ("[.]"): runs only when named, by tools/regen_golden.py brushes. Each fixture
// keeps its stroke, camera and mesh; its preset becomes the brush's current default
// (what the golden test requires), so a change of defaults shows in the diff.
TEST_CASE("Regenerate the golden brush fixtures", "[.][regen-golden-brushes]") {
    for (std::size_t k = 0; k < kBrushKindCount; ++k) {
        const auto kind = static_cast<BrushKind>(k);
        if (kind == BrushKind::Freeze) {
            continue;
        }
        StrokeFixture fixture =
            std::filesystem::exists(fixturePath(kind)) ? loadFixture(kind) : defaultFixture(kind);
        fixture.settings.preset = defaultBrushPreset(kind);
        fixture.settings.stampImage = nullptr;
        resolveGoldenAlphas(fixture);
        MultiresMesh mesh = fixtureMesh(fixture);
        const std::vector<Vec3> before = mesh.active().positions;
        REQUIRE(replayStroke(mesh, fixture) != nullptr);
        fixture.moved = movedVertices(before, mesh.active().positions);

        std::ofstream file(fixturePath(kind), std::ios::binary | std::ios::trunc);
        REQUIRE(file);
        file << writeStrokeFixture(fixture);
        REQUIRE(file.good());
        std::cout << "wrote " << fixture.moved.size() << " moved vertices to " << fixturePath(kind).string()
                  << '\n';
    }
}
