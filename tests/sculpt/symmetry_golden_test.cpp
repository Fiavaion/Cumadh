// Golden test of a symmetric stroke (PRD M2 golden brush tests, applied to "Symmetry:
// X/Y/Z world"; ADR-012): tests/golden/brush_sculpt_mirror_x.json is the Sculpt brush's
// golden stroke format (sculpt/stroke_fixture.h) with "symmetry": "x". The replay must
// leave the stored positions, on both sides of the sphere, within the brush goldens'
// tolerance (brush_golden_test.cpp explains it), and the stored result must itself be
// mirrored.
//
// Rewritten only by `python tools/regen_golden.py brushes` (the hidden test below shares
// the brushes' tag); review the diff before committing.

#include "../core/mesh/mirror_test_meshes.h"
#include "core/mesh/mesh.h"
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

std::filesystem::path fixturePath() {
    return std::filesystem::path(CUMADH_GOLDEN_DIR) / "brush_sculpt_mirror_x.json";
}

StrokeFixture defaultFixture() {
    StrokeFixture fixture;
    fixture.meshPath = "tests/data/quad_sphere.obj";
    fixture.level = 3;
    fixture.camera = sphereCamera();
    fixture.viewport = kViewport;
    fixture.settings.brush = BrushKind::Sculpt;
    fixture.settings.preset = defaultBrushPreset(BrushKind::Sculpt);
    fixture.settings.symmetry.mode = SymmetryMode::World;
    fixture.settings.symmetry.plane = MirrorPlane{Vec3{}, SymmetryAxis::X};
    // Across the centre line and out to the +X side: straddling and clear dabs both.
    fixture.samples = curvedStroke(Vec2{360.0f, 230.0f}, Vec2{430.0f, 260.0f}, Vec2{500.0f, 340.0f}, 60);
    return fixture;
}

StrokeFixture loadFixture() {
    std::string error;
    const std::optional<StrokeFixture> fixture = parseStrokeFixture(readText(fixturePath()), error);
    INFO(fixturePath().string() << ": " << error);
    REQUIRE(fixture.has_value());
    return *fixture;
}

} // namespace

TEST_CASE("Golden symmetric stroke: X-mirrored Sculpt on the level-3 sphere leaves the stored positions",
          "[sculpt][golden][symmetry]") {
    const StrokeFixture fixture = loadFixture();
    REQUIRE(fixture.settings.symmetry.mode == SymmetryMode::World);
    REQUIRE(fixture.settings.symmetry.plane.axis == SymmetryAxis::X);
    CHECK(fixture.settings.preset == defaultBrushPreset(BrushKind::Sculpt));
    MultiresMesh mesh = goldenSphere(fixture.level);
    const std::vector<Vec3> before = mesh.active().positions;
    REQUIRE(replayStroke(mesh, fixture) != nullptr);
    const std::vector<Vec3>& after = mesh.active().positions;

    std::vector<Vec3> expected = before;
    std::size_t plus = 0;
    std::size_t minus = 0;
    for (const MovedVertex& m : fixture.moved) {
        REQUIRE(m.vertex < expected.size());
        expected[m.vertex] = m.position;
        (before[m.vertex].x > 0.0f ? plus : minus) += 1;
    }
    CHECK(plus > 100); // both sides are in the golden
    CHECK(minus > 100);
    float worst = 0.0f;
    for (std::size_t v = 0; v < after.size(); ++v) {
        const Vec3 d = after[v] - expected[v];
        worst = std::fmax(worst, std::fmax(std::fabs(d.x), std::fmax(std::fabs(d.y), std::fabs(d.z))));
    }
    INFO("largest difference " << worst);
    CHECK(worst <= kTolerance);

    // The stored result is itself mirrored in X.
    const std::vector<uint32_t> pair = cumadh::test::geometricMirror(before, 0, 1e-4f);
    float asymmetry = 0.0f;
    for (std::size_t v = 0; v < expected.size(); ++v) {
        REQUIRE(pair[v] != cumadh::test::kUnpaired);
        const Vec3 p = expected[v];
        asymmetry = std::fmax(asymmetry, length(Vec3{-p.x, p.y, p.z} - expected[pair[v]]));
    }
    CHECK(asymmetry <= 1e-6f);
}

// Hidden ("[.]"): runs only when named, by tools/regen_golden.py brushes.
TEST_CASE("Regenerate the golden symmetric stroke fixture", "[.][regen-golden-brushes]") {
    StrokeFixture fixture = std::filesystem::exists(fixturePath()) ? loadFixture() : defaultFixture();
    MultiresMesh mesh = goldenSphere(fixture.level);
    const std::vector<Vec3> before = mesh.active().positions;
    REQUIRE(replayStroke(mesh, fixture) != nullptr);
    fixture.moved = movedVertices(before, mesh.active().positions);

    std::ofstream file(fixturePath(), std::ios::binary | std::ios::trunc);
    REQUIRE(file);
    file << writeStrokeFixture(fixture);
    REQUIRE(file.good());
    std::cout << "wrote " << fixture.moved.size() << " moved vertices to " << fixturePath().string() << '\n';
}
