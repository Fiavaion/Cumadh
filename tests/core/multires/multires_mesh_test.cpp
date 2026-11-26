// Multiresolution levels (core/multires/multires_mesh.h, ADR-008): level operations,
// detail that survives lower-level edits (PRD D7), smooth propagation (PRD M2), and the
// memory estimate behind the max-level guard.

#include "core/mesh/edges.h"
#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"
#include "core/mesh/triangulate.h"
#include "core/multires/multires_mesh.h"
#include "core/multires/subdivision.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using cumadh::AddLevelStatus;
using cumadh::Mesh;
using cumadh::MultiresMesh;
using cumadh::TangentFrame;
using cumadh::Vec3;

namespace {

std::vector<uint32_t> allVertices(const Mesh& mesh) {
    std::vector<uint32_t> vertices(mesh.positions.size());
    std::iota(vertices.begin(), vertices.end(), 0u);
    return vertices;
}

void addLevels(MultiresMesh& mesh, int count) {
    for (int i = 0; i < count; ++i) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
}

// Each vertex's offset at level k, recomputed from scratch rather than read from the
// level's stored arrays: the smoothed positions re-derived from level k - 1, their
// frames, and the offset of the shown position in them.
std::vector<Vec3> offsetsInFrames(const MultiresMesh& mesh, std::size_t k) {
    const Mesh& below = mesh.level(k - 1);
    const Mesh& level = mesh.level(k);
    std::vector<Vec3> smoothed(level.positions.size());
    std::string error;
    REQUIRE(cumadh::smoothInto(below, below.positions, smoothed, error));
    const std::vector<TangentFrame> frames = cumadh::computeTangentFrames(level, smoothed);
    std::vector<Vec3> offsets(level.positions.size());
    for (std::size_t v = 0; v < offsets.size(); ++v) {
        offsets[v] = frames[v].toLocal(level.positions[v] - smoothed[v]);
    }
    return offsets;
}

float largestDifference(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    REQUIRE(a.size() == b.size());
    float largest = 0.0f;
    for (std::size_t i = 0; i < a.size(); ++i) {
        largest = std::max(largest, cumadh::length(a[i] - b[i]));
    }
    return largest;
}

// Sculpts every vertex of the active level: a wave along its normal plus a sideways
// push, so the detail has components in all three frame axes.
void sculptWaves(MultiresMesh& mesh, float amplitude) {
    const std::size_t k = mesh.activeLevel();
    const Mesh& level = mesh.level(k);
    const std::vector<TangentFrame>& frames = mesh.levelData(k).frames;
    std::vector<Vec3> moved(level.positions.size());
    for (std::size_t v = 0; v < moved.size(); ++v) {
        const Vec3 p = level.positions[v];
        const float wave = amplitude * std::sin(9.0f * p.x) * std::cos(7.0f * p.y);
        moved[v] = p + frames[v].normal * wave + frames[v].tangent * (0.3f * wave);
    }
    REQUIRE(mesh.setPositions(k, allVertices(level), moved));
}

Vec3 turn(Vec3 p) { return {-p.y, p.x, p.z}; } // 90 degrees about Z

} // namespace

TEST_CASE("Multires: adding levels follows Catmull-Clark counts", "[core][multires]") {
    for (const uint32_t n : {1u, 4u}) { // a cube, and a 96-quad sphere
        MultiresMesh mesh(cumadh::makeQuadSphere(n));
        CHECK(mesh.levelCount() == 1);
        // An imported base's edges are counted only when asked (not on import).
        CHECK_FALSE(mesh.levelData(0).edgeCount.has_value());
        CHECK(mesh.counts(0).edges == cumadh::uniqueEdges(mesh.base()).size());
        addLevels(mesh, 3);
        CHECK(mesh.levelData(0).edgeCount.has_value()); // learnt from the first build
        CHECK(mesh.levelCount() == 4);
        CHECK(mesh.activeLevel() == 3);
        for (std::size_t k = 0; k <= 3; ++k) {
            const uint64_t faces = 6ull * n * n * (1ull << (2 * k));
            CHECK(mesh.level(k).faces.size() == faces);
            CHECK(mesh.level(k).positions.size() == faces + 2);
            CHECK(mesh.counts(k).edges == cumadh::uniqueEdges(mesh.level(k)).size());
        }
    }
}

TEST_CASE("Multires: detail survives an edit of a lower level (PRD D7)", "[core][multires]") {
    MultiresMesh mesh(cumadh::makeQuadSphere(4));
    addLevels(mesh, 3);
    sculptWaves(mesh, 0.05f);
    const std::vector<Vec3> detailBefore = offsetsInFrames(mesh, 3);
    const std::vector<Vec3> shownBefore = mesh.level(3).positions;
    REQUIRE(largestDifference(detailBefore, std::vector<Vec3>(detailBefore.size())) >
            0.04f); // there is detail

    SECTION("a rigid turn of level 1 turns the level-3 detail with it") {
        REQUIRE(mesh.setActiveLevel(1));
        const Vec3 shift{0.2f, -0.1f, 0.3f};
        std::vector<Vec3> moved;
        for (const Vec3& p : mesh.level(1).positions) {
            moved.push_back(turn(p) + shift);
        }
        REQUIRE(mesh.setPositions(1, allVertices(mesh.level(1)), moved));
        CHECK_FALSE(mesh.isCurrent(2));
        CHECK_FALSE(mesh.isCurrent(3));
        REQUIRE(mesh.setActiveLevel(3));

        CHECK(largestDifference(offsetsInFrames(mesh, 3), detailBefore) < 1e-4f);
        std::vector<Vec3> expected;
        for (const Vec3& p : shownBefore) {
            expected.push_back(turn(p) + shift);
        }
        CHECK(largestDifference(mesh.level(3).positions, expected) < 1e-4f);
    }
    SECTION("a stretch of level 1 keeps the level-3 detail in its frames") {
        REQUIRE(mesh.setActiveLevel(1));
        std::vector<Vec3> moved;
        for (const Vec3& p : mesh.level(1).positions) {
            moved.push_back(p.x > 0.0f ? Vec3{p.x * 1.4f, p.y, p.z} : p);
        }
        REQUIRE(mesh.setPositions(1, allVertices(mesh.level(1)), moved));
        REQUIRE(mesh.setActiveLevel(3));

        CHECK(largestDifference(offsetsInFrames(mesh, 3), detailBefore) < 1e-4f);
        CHECK(largestDifference(mesh.level(3).positions, shownBefore) > 0.2f); // the surface did move
    }
}

// PRD M2: "Editing level 2 then stepping to level 5 shows the edit propagated as Mudbox
// does (smooth propagation, detail preserved)". The numeric half; `cumadh --smoke-multires`
// shows the picture.
TEST_CASE("Multires: an edit at level 2 reaches level 5 smoothly, keeping its detail", "[core][multires]") {
    MultiresMesh mesh(cumadh::makeQuadSphere(2)); // 24 quads; level 5 has 24 576
    addLevels(mesh, 5);
    sculptWaves(mesh, 0.01f); // level-5 detail
    const std::vector<Vec3> detailBefore = offsetsInFrames(mesh, 5);
    const std::vector<Vec3> smoothedBefore = mesh.levelData(5).smoothed;

    // A bump at level 2: vertices within `radius` of the pole rise along their normal.
    constexpr float kHeight = 0.1f;
    constexpr float kRadius = 0.5f;
    const Vec3 pole{0, 0, 1};
    REQUIRE(mesh.setActiveLevel(2));
    const Mesh& level2 = mesh.level(2);
    std::vector<uint32_t> bumped;
    std::vector<Vec3> moved;
    for (uint32_t v = 0; v < level2.positions.size(); ++v) {
        const Vec3 p = level2.positions[v];
        const float s = cumadh::length(p - pole) / kRadius;
        if (s < 1.0f) {
            bumped.push_back(v);
            moved.push_back(p + mesh.levelData(2).frames[v].normal * (kHeight * (1 - s * s) * (1 - s * s)));
        }
    }
    REQUIRE(bumped.size() > 4);
    REQUIRE(mesh.setPositions(2, bumped, moved));
    REQUIRE(mesh.setActiveLevel(5));

    // Detail preserved: every level-5 offset is unchanged in its (moved) frame.
    CHECK(largestDifference(offsetsInFrames(mesh, 5), detailBefore) < 1e-5f);

    // Propagated: the smoothed level-5 surface rose under the bump and nowhere far away.
    const Mesh& level5 = mesh.level(5);
    const std::vector<Vec3>& smoothedAfter = mesh.levelData(5).smoothed;
    std::vector<Vec3> delta(smoothedAfter.size());
    float largest = 0.0f;
    for (std::size_t v = 0; v < delta.size(); ++v) {
        delta[v] = smoothedAfter[v] - smoothedBefore[v];
        largest = std::max(largest, cumadh::length(delta[v]));
        if (cumadh::length(smoothedBefore[v] - pole) > kRadius + 0.6f) {
            REQUIRE(cumadh::length(delta[v]) < 1e-6f); // Catmull-Clark support is local
        }
    }
    CHECK(largest > 0.5f * kHeight);
    CHECK(largest < 1.05f * kHeight);

    // Smooth: across every level-5 edge the change varies no faster than a few times the
    // bump's own steepest slope (1.54 h / r). Moving only the edited vertices' children,
    // a step at one level-5 edge, is about 20 times steeper.
    float steepest = 0.0f;
    for (const cumadh::Edge& edge : cumadh::uniqueEdges(level5)) {
        const float along = cumadh::length(smoothedBefore[edge.v0] - smoothedBefore[edge.v1]);
        steepest = std::max(steepest, cumadh::length(delta[edge.v0] - delta[edge.v1]) / along);
    }
    CHECK(steepest < 4.0f * kHeight / kRadius);
    UNSCOPED_INFO("level-5 rise " << largest << ", steepest change " << steepest << " per unit");
}

TEST_CASE("Multires: stepping, deleting the highest level and deleting lower levels", "[core][multires]") {
    MultiresMesh mesh(cumadh::makeQuadSphere(2));
    CHECK_FALSE(mesh.stepUp());
    CHECK_FALSE(mesh.stepDown());
    CHECK_FALSE(mesh.deleteHighestLevel()); // the base stays
    CHECK_FALSE(mesh.deleteLowerLevels());

    addLevels(mesh, 3);
    CHECK_FALSE(mesh.stepUp()); // already at the top
    CHECK(mesh.stepDown());
    CHECK(mesh.activeLevel() == 2);
    CHECK(mesh.stepDown());
    CHECK(mesh.activeLevel() == 1);
    CHECK(mesh.stepUp());
    CHECK(mesh.activeLevel() == 2);
    CHECK_FALSE(mesh.setActiveLevel(4));

    SECTION("deleting the highest level while on it moves down a level") {
        REQUIRE(mesh.setActiveLevel(3));
        CHECK(mesh.deleteHighestLevel());
        CHECK(mesh.levelCount() == 3);
        CHECK(mesh.activeLevel() == 2);
        REQUIRE(mesh.setActiveLevel(0));
        CHECK(mesh.deleteHighestLevel());
        CHECK(mesh.deleteHighestLevel());
        CHECK(mesh.levelCount() == 1);
        CHECK(mesh.activeLevel() == 0);
        CHECK_FALSE(mesh.deleteHighestLevel());
    }
    SECTION("deleting lower levels makes the active level the base, keeping what is above") {
        sculptWaves(mesh, 0.02f); // level-2 detail
        REQUIRE(mesh.setActiveLevel(3));
        sculptWaves(mesh, 0.01f); // level-3 detail
        const std::vector<Vec3> shownAtTop = mesh.level(3).positions;
        REQUIRE(mesh.setActiveLevel(2));
        const std::vector<Vec3> newBase = mesh.level(2).positions;

        CHECK(mesh.deleteLowerLevels());
        CHECK(mesh.levelCount() == 2);
        CHECK(mesh.activeLevel() == 0);
        CHECK(mesh.base().positions == newBase);
        CHECK(mesh.levelData(0).detail.empty());
        CHECK(mesh.levelData(0).smoothed.empty());
        REQUIRE(mesh.setActiveLevel(1));
        CHECK(mesh.active().positions == shownAtTop);
    }
}

TEST_CASE("Multires: stale levels are updated before they are shown or built on", "[core][multires]") {
    MultiresMesh mesh(cumadh::makeQuadSphere(2));
    addLevels(mesh, 2);
    REQUIRE(mesh.setActiveLevel(0));
    std::vector<Vec3> moved = mesh.base().positions;
    moved[0] = moved[0] * 1.5f;
    REQUIRE(mesh.setPositions(0, std::vector<uint32_t>{0}, std::vector<Vec3>{moved[0]}));
    CHECK_FALSE(mesh.isCurrent(1));
    const cumadh::LevelBuild stale = mesh.buildNextLevel();
    CHECK_FALSE(stale.level.has_value());
    CHECK_THAT(stale.error, ContainsSubstring("must be updated"));
    // Editing a stale level is refused.
    CHECK_FALSE(mesh.setPositions(2, std::vector<uint32_t>{0}, std::vector<Vec3>{Vec3{}}));

    // addLevel updates first, then adds on top and shows the new level.
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    CHECK(mesh.activeLevel() == 3);
    for (std::size_t k = 0; k <= 3; ++k) {
        CHECK(mesh.isCurrent(k));
    }
    Mesh coarse = mesh.base();
    for (std::size_t k = 1; k <= 3; ++k) {
        const Mesh expected = cumadh::subdivide(coarse, coarse.positions).mesh;
        CHECK(largestDifference(mesh.level(k).positions, expected.positions) == 0.0f); // no detail anywhere
        coarse = expected;
    }
}

TEST_CASE("Multires: setPositions refuses bad input and changes nothing", "[core][multires]") {
    MultiresMesh mesh(cumadh::makeQuadSphere(1));
    addLevels(mesh, 1);
    const std::vector<Vec3> before = mesh.active().positions;
    CHECK_FALSE(mesh.setPositions(1, std::vector<uint32_t>{0, 999}, std::vector<Vec3>{Vec3{}, Vec3{}}));
    CHECK_FALSE(mesh.setPositions(1, std::vector<uint32_t>{0}, std::vector<Vec3>{}));
    CHECK_FALSE(mesh.setPositions(5, std::vector<uint32_t>{0}, std::vector<Vec3>{Vec3{}}));
    CHECK(mesh.active().positions == before);
    CHECK(mesh.isCurrent(1));
}

TEST_CASE("Multires: copies do not share levels", "[core][multires]") {
    MultiresMesh original(cumadh::makeQuadSphere(2));
    addLevels(original, 1);
    MultiresMesh copy = original;
    sculptWaves(copy, 0.05f);
    CHECK_FALSE(copy.active().positions == original.active().positions);
    CHECK(original.sharedLevel(1) != copy.sharedLevel(1));

    MultiresMesh moved = std::move(copy);
    CHECK(moved.levelCount() == 2);
    CHECK(copy.levelCount() == 1); // moved-from: one empty base
    CHECK(copy.base().positions.empty());
}

TEST_CASE("Multires: the memory estimate matches what a level allocates", "[core][multires]") {
    Mesh withUvs = cumadh::makeQuadSphere(3);
    withUvs.uvs.resize(withUvs.corners.size());
    for (std::size_t c = 0; c < withUvs.uvs.size(); ++c) {
        const Vec3 p = withUvs.positions[withUvs.corners[c]];
        withUvs.uvs[c] = {0.5f + 0.5f * p.x, 0.5f + 0.5f * p.y}; // any values; seams where they differ
    }
    for (Mesh base : {cumadh::makeQuadSphere(4), withUvs}) {
        MultiresMesh mesh(std::move(base));
        for (int k = 1; k <= 3; ++k) {
            const uint64_t before = mesh.allocatedBytes();
            const cumadh::MemoryEstimate estimate = mesh.estimateNextLevel();
            REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
            const uint64_t added = mesh.allocatedBytes() - before;
            // PRD M2 allows 10 %; the arrays are sized exactly, so it is exact here.
            CHECK(added == estimate.cpuBytes);
            // The new level's BVH (the shown level's only): per-vertex arrays exactly,
            // per-leaf ones estimated.
            const uint64_t bvh = mesh.levelBvh(mesh.activeLevel())->allocatedBytes();
            CHECK(bvh >= estimate.bvhBytes * 9 / 10);
            CHECK(bvh <= estimate.bvhBytes * 11 / 10);
            for (std::size_t other = 0; other < mesh.activeLevel(); ++other) {
                CHECK(mesh.levelBvh(other) == nullptr);
            }
            // GPU: what render::GpuMesh::upload allocates for this level.
            const Mesh& level = mesh.active();
            const uint64_t gpu = level.positions.size() * (2 * sizeof(Vec3) + sizeof(float)) +
                                 cumadh::triangleCount(level) * 12 +
                                 cumadh::uniqueEdges(level).size() * sizeof(cumadh::Edge);
            CHECK(estimate.gpuBytes == gpu);
            CHECK(estimate.transientBytes > 0);
        }
    }
}

TEST_CASE("Multires: a level over the memory budget is refused with its estimate", "[core][multires]") {
    MultiresMesh mesh(cumadh::makeQuadSphere(4));
    const cumadh::MemoryEstimate next = mesh.estimateNextLevel();
    const uint64_t peak =
        mesh.allocatedBytes() + mesh.indexBytes() + next.cpuBytes + next.bvhBytes + next.transientBytes;

    const cumadh::AddLevelResult overRam = mesh.addLevel(cumadh::MemoryBudget{peak - 1, 0});
    CHECK(overRam.status == AddLevelStatus::OverBudget);
    CHECK(overRam.estimate.cpuBytes == next.cpuBytes);
    CHECK(mesh.levelCount() == 1);

    const cumadh::AddLevelResult overGpu = mesh.addLevel(cumadh::MemoryBudget{0, next.gpuBytes - 1});
    CHECK(overGpu.status == AddLevelStatus::OverBudget);
    CHECK(mesh.levelCount() == 1);

    CHECK(mesh.addLevel(cumadh::MemoryBudget{peak, next.gpuBytes}).status == AddLevelStatus::Added);
    CHECK(mesh.levelCount() == 2);
}
