// Partial re-smoothing (core/multires/partial_resmooth.h, ADR-009): the local stencils
// equal OpenSubdiv's bit for bit, and re-smoothing only what an edit reaches gives the
// same levels as re-smoothing them all.

#include "core/bvh/bvh_test_meshes.h"
#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/multires/partial_resmooth.h"
#include "core/multires/subdivision.h"
#include "core/multires/tangent_frame.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <random>
#include <string>
#include <vector>

using cumadh::Mesh;
using cumadh::MultiresMesh;
using cumadh::TangentFrame;
using cumadh::Vec3;

namespace {

template <typename T>
bool sameBits(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0;
}

// Every stored array of every level, bit for bit.
void checkSameLevels(const MultiresMesh& a, const MultiresMesh& b) {
    REQUIRE(a.levelCount() == b.levelCount());
    for (std::size_t k = 0; k < a.levelCount(); ++k) {
        INFO("level " << k);
        CHECK(sameBits(a.level(k).positions, b.level(k).positions));
        CHECK(sameBits(a.levelData(k).smoothed, b.levelData(k).smoothed));
        CHECK(sameBits(a.levelData(k).frames, b.levelData(k).frames));
        CHECK(sameBits(a.levelData(k).detail, b.levelData(k).detail));
    }
}

// Moves `count` random vertices of the active level by up to `size`, in both meshes.
void randomEdit(MultiresMesh& a, MultiresMesh& b, std::mt19937& random, int count, float size) {
    const std::size_t k = a.activeLevel();
    const Mesh& level = a.level(k);
    std::uniform_int_distribution<uint32_t> pick(0, level.vertexCount() - 1);
    std::uniform_real_distribution<float> offset(-size, size);
    std::vector<uint32_t> vertices;
    std::vector<Vec3> positions;
    for (int i = 0; i < count; ++i) {
        const uint32_t v = pick(random);
        vertices.push_back(v);
        positions.push_back(level.positions[v] + Vec3{offset(random), offset(random), offset(random)});
    }
    REQUIRE(a.setPositions(k, vertices, positions));
    REQUIRE(b.setPositions(k, vertices, positions));
}

// Waves over the whole active level, so every level has detail of its own.
void sculptEverything(MultiresMesh& a, MultiresMesh& b, float amplitude) {
    const std::size_t k = a.activeLevel();
    const Mesh& level = a.level(k);
    std::vector<uint32_t> vertices(level.vertexCount());
    std::vector<Vec3> positions(level.vertexCount());
    for (uint32_t v = 0; v < level.vertexCount(); ++v) {
        const Vec3 p = level.positions[v];
        vertices[v] = v;
        positions[v] = p + Vec3{0.3f, -0.2f, 1.0f} * (amplitude * std::sin(11.0f * p.x + 5.0f * p.y));
    }
    REQUIRE(a.setPositions(k, vertices, positions));
    REQUIRE(b.setPositions(k, vertices, positions));
}

} // namespace

TEST_CASE("Partial re-smoothing: the local stencils equal OpenSubdiv bit for bit", "[core][multires]") {
    for (const cumadh::test::NamedMesh& named : cumadh::test::manifoldMeshes()) {
        MultiresMesh mesh(named.mesh);
        for (int k = 0; k < 3; ++k) {
            REQUIRE(mesh.addLevel().status == cumadh::AddLevelStatus::Added);
        }
        const cumadh::CompressedRows around = cumadh::baseVertexFaces(mesh.base());
        const std::vector<uint8_t> everything(mesh.base().faceCount(), 1);
        for (std::size_t k = 1; k <= 3; ++k) {
            INFO(named.name << ", level " << k);
            const Mesh& coarse = mesh.level(k - 1);
            std::vector<Vec3> expected(mesh.level(k).positions.size());
            std::string error;
            REQUIRE(cumadh::smoothInto(coarse, coarse.positions, expected, error));
            const std::vector<TangentFrame> expectedFrames =
                cumadh::computeTangentFrames(mesh.level(k), expected);

            Mesh fine = mesh.level(k);
            std::vector<Vec3> smoothed(fine.positions.size(), Vec3{-9, -9, -9});
            std::vector<TangentFrame> frames(fine.positions.size());
            const std::vector<Vec3> detail(fine.positions.size());
            const cumadh::LayerStack noLayers;
            uint64_t recomputed = 0;
            REQUIRE(cumadh::resmoothRegion(mesh.base(), around, k, coarse, everything,
                                           {fine, smoothed, frames, detail, fine.positions, noLayers},
                                           &recomputed));
            CHECK(recomputed == fine.positions.size());
            CHECK(sameBits(smoothed, expected));
            CHECK(sameBits(frames, expectedFrames));
            CHECK(sameBits(fine.positions, expected)); // no detail: final = smoothed
        }
    }
}

TEST_CASE("Partial re-smoothing: the reach of an edit, in base-face rings", "[core][multires]") {
    CHECK(cumadh::resmoothReach(0, 1) == 2);
    CHECK(cumadh::resmoothReach(0, 2) == 3);
    CHECK(cumadh::resmoothReach(0, 6) == 3);
    CHECK(cumadh::resmoothReach(1, 2) == 1);
    CHECK(cumadh::resmoothReach(1, 6) == 2);
    CHECK(cumadh::resmoothReach(2, 3) == 1);
    CHECK(cumadh::resmoothReach(4, 6) == 1);
}

TEST_CASE("Partial re-smoothing: local updates equal full re-smoothing, bit for bit", "[core][multires]") {
    std::mt19937 random(2026);
    std::vector<cumadh::test::NamedMesh> meshes = cumadh::test::manifoldMeshes();
    meshes.push_back({"large quad sphere", cumadh::makeQuadSphere(8)}); // regions well under half
    // Scenarios (not SECTIONs: Catch2 enters a section once per run, not once per mesh).
    for (int scenario = 0; scenario < 4; ++scenario) {
        for (const cumadh::test::NamedMesh& named : meshes) {
            INFO(named.name << ", scenario " << scenario);
            MultiresMesh partial(named.mesh);
            MultiresMesh full(named.mesh);
            full.setPartialResmoothing(false);
            for (int k = 0; k < 4; ++k) {
                REQUIRE(partial.addLevel().status == cumadh::AddLevelStatus::Added);
                REQUIRE(full.addLevel().status == cumadh::AddLevelStatus::Added);
            }
            // Detail on every level first, so frames and offsets all matter.
            for (std::size_t k = 1; k <= 4; ++k) {
                REQUIRE(partial.setActiveLevel(k));
                REQUIRE(full.setActiveLevel(k));
                sculptEverything(partial, full, 0.01f / static_cast<float>(k));
            }
            checkSameLevels(partial, full);
            const cumadh::ResmoothStats before = partial.resmoothStats();
            const auto show = [&](std::size_t k) {
                REQUIRE(partial.setActiveLevel(k));
                REQUIRE(full.setActiveLevel(k));
            };
            switch (scenario) {
            case 0: // an edit of level 1
                show(1);
                randomEdit(partial, full, random, 3, 0.05f);
                break;
            case 1: // an edit of the base
                show(0);
                randomEdit(partial, full, random, 2, 0.05f);
                break;
            case 2: // edits of levels 3 and then 1, before either reaches the top
                show(3);
                randomEdit(partial, full, random, 4, 0.02f);
                show(1);
                randomEdit(partial, full, random, 1, 0.05f);
                break;
            default: // an edit of level 1 shown at level 2, edited there too, then level 4
                show(1);
                randomEdit(partial, full, random, 2, 0.05f);
                show(2);
                checkSameLevels(partial, full); // levels 3 and 4 still stale in both
                randomEdit(partial, full, random, 2, 0.03f);
                break;
            }
            show(4);
            checkSameLevels(partial, full);
            const cumadh::ResmoothStats after = partial.resmoothStats();
            if (named.name == "large quad sphere") {
                CHECK(after.partialLevels > before.partialLevels); // the local path really ran
                CHECK(after.fullLevels == before.fullLevels);
            }
            CHECK(full.resmoothStats().partialLevels == 0);
        }
    }
}

TEST_CASE("Partial re-smoothing: a non-manifold region falls back to full re-smoothing", "[core][multires]") {
    constexpr uint32_t kCells = 14;
    MultiresMesh partial(cumadh::test::makeFin(kCells));
    MultiresMesh full(cumadh::test::makeFin(kCells));
    full.setPartialResmoothing(false);
    REQUIRE(partial.addLevel().status == cumadh::AddLevelStatus::Added);
    REQUIRE(full.addLevel().status == cumadh::AddLevelStatus::Added);
    const auto moveBaseVertex = [&](uint32_t v) {
        REQUIRE(partial.setActiveLevel(0));
        REQUIRE(full.setActiveLevel(0));
        const std::vector<uint32_t> vertices{v};
        const std::vector<Vec3> positions{partial.base().positions[v] + Vec3{0.0f, 0.0f, 0.1f}};
        REQUIRE(partial.setPositions(0, vertices, positions));
        REQUIRE(full.setPositions(0, vertices, positions));
        REQUIRE(partial.setActiveLevel(1));
        REQUIRE(full.setActiveLevel(1));
        checkSameLevels(partial, full);
    };

    // Far from the fin: the local path.
    cumadh::ResmoothStats before = partial.resmoothStats();
    moveBaseVertex(cumadh::test::patchVertex(kCells, 11, 11));
    CHECK(partial.resmoothStats().partialLevels == before.partialLevels + 1);
    // A vertex of the fin's edge: its region holds the non-manifold edge, so the level is
    // re-smoothed in full, with the same result.
    before = partial.resmoothStats();
    moveBaseVertex(cumadh::test::patchVertex(kCells, 2, 2));
    CHECK(partial.resmoothStats().fullLevels == before.fullLevels + 1);
    CHECK(partial.resmoothStats().partialLevels == before.partialLevels);
}
