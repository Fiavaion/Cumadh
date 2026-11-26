// Partial GPU updates on the CPU side (core/bvh/vertex_patch.h, ADR-009): applying a
// patch to buffers uploaded in slot order gives exactly the buffers a full upload of
// the edited level gives, and merging patches equals applying them in turn.

#include "core/bvh/base_bvh.h"
#include "core/bvh/bvh_test_meshes.h"
#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

using cumadh::LevelBvh;
using cumadh::Mesh;
using cumadh::Vec3;
using cumadh::VertexPatch;

namespace {

// What render::GpuMesh::upload puts in the vertex buffers: positions and normals in slot
// order.
struct Buffers {
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
};

Buffers fullUpload(const Mesh& mesh, const LevelBvh& bvh) {
    const std::vector<Vec3> normals = cumadh::computeVertexNormals(mesh);
    Buffers buffers;
    for (const uint32_t v : bvh.slotVertex()) {
        buffers.positions.push_back(mesh.positions[v]);
        buffers.normals.push_back(normals[v]);
    }
    return buffers;
}

void apply(Buffers& buffers, const VertexPatch& patch) {
    for (const VertexPatch::Range& range : patch.ranges) {
        for (uint32_t i = 0; i < range.count; ++i) {
            buffers.positions[range.firstSlot + i] = patch.positions[range.offset + i];
            buffers.normals[range.firstSlot + i] = patch.normals[range.offset + i];
        }
    }
}

bool sameBits(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0;
}

// A dab: the vertices within `radius` of `centre` rise along +Z by a smooth bump.
void dab(Mesh& mesh, LevelBvh& bvh, Vec3 centre, float radius, std::vector<uint32_t>& moved) {
    std::vector<cumadh::GatherHit> hits;
    bvh.gather(mesh, centre, radius, hits);
    moved.clear();
    for (const cumadh::GatherHit& hit : hits) {
        const float s = hit.distance / radius;
        mesh.positions[hit.vertex] += Vec3{0.0f, 0.0f, 0.1f * (1 - s * s) * (1 - s * s)};
        moved.push_back(hit.vertex);
    }
    bvh.verticesMoved(mesh, moved);
}

} // namespace

TEST_CASE("Vertex patch: a patched upload equals a full upload, bit for bit", "[core][bvh]") {
    for (const cumadh::test::NamedMesh& named : cumadh::test::manifoldMeshes()) {
        INFO(named.name);
        cumadh::MultiresMesh multires(named.mesh);
        REQUIRE(multires.addLevel().status == cumadh::AddLevelStatus::Added);
        REQUIRE(multires.addLevel().status == cumadh::AddLevelStatus::Added);
        Mesh level = multires.active();
        const auto base = std::make_shared<const cumadh::BaseBvh>(multires.base());
        const std::shared_ptr<LevelBvh> bvh = LevelBvh::build(base, multires.base(), level, 2, 8);
        REQUIRE(bvh);
        Buffers gpu = fullUpload(level, *bvh);

        std::vector<uint32_t> moved;
        dab(level, *bvh, level.positions[0], 0.3f, moved);
        REQUIRE(moved.size() > 3);
        const std::vector<uint32_t> dirty = bvh->takeDirtyLeaves();
        CHECK(dirty == bvh->leavesOwning(moved));
        const VertexPatch patch = makeVertexPatch(level, *bvh, dirty);
        CHECK(patch.orderId == bvh->orderId());
        CHECK(patch.positions.size() < level.positions.size()); // only part of the level
        CHECK(patch.ranges.size() > dirty.size());              // with the neighbours

        apply(gpu, patch);
        const Buffers expected = fullUpload(level, *bvh);
        CHECK(sameBits(gpu.positions, expected.positions));
        CHECK(sameBits(gpu.normals, expected.normals));
    }
}

TEST_CASE("Vertex patch: merged patches equal the patches applied in turn", "[core][bvh]") {
    cumadh::MultiresMesh multires(cumadh::makeQuadSphere(4));
    REQUIRE(multires.addLevel().status == cumadh::AddLevelStatus::Added);
    Mesh level = multires.active();
    const auto base = std::make_shared<const cumadh::BaseBvh>(multires.base());
    const std::shared_ptr<LevelBvh> bvh = LevelBvh::build(base, multires.base(), level, 1, 4);
    REQUIRE(bvh);
    Buffers inTurn = fullUpload(level, *bvh);
    Buffers merged = inTurn;

    // Three overlapping dabs, each patched as a stroke worker would after it.
    std::vector<VertexPatch> patches;
    std::vector<uint32_t> moved;
    for (const Vec3 centre : {Vec3{0.1f, 0.2f, 1.0f}, Vec3{0.25f, 0.2f, 1.0f}, Vec3{0.6f, 0.0f, 0.8f}}) {
        dab(level, *bvh, centre, 0.35f, moved);
        REQUIRE_FALSE(moved.empty());
        patches.push_back(makeVertexPatch(level, *bvh, bvh->takeDirtyLeaves()));
        apply(inTurn, patches.back());
    }
    const std::vector<const VertexPatch*> pointers{&patches[0], &patches[1], &patches[2]};
    const VertexPatch combined = cumadh::mergeVertexPatches(pointers);
    for (std::size_t i = 1; i < combined.ranges.size(); ++i) {
        CHECK(combined.ranges[i - 1].leaf < combined.ranges[i].leaf); // each leaf once
    }
    apply(merged, combined);
    CHECK(sameBits(merged.positions, inTurn.positions));
    CHECK(sameBits(merged.normals, inTurn.normals));
    const Buffers expected = fullUpload(level, *bvh);
    CHECK(sameBits(merged.normals, expected.normals));

    // A patch in another order (a stale one from before a level switch) is left out.
    VertexPatch stale = patches[0];
    stale.orderId += 1000;
    const std::vector<const VertexPatch*> withStale{&stale, &patches[2]};
    CHECK(cumadh::mergeVertexPatches(withStale).ranges.size() == patches[2].ranges.size());
}

// ADR-013: a patch of hundreds of leaves (a layer toggle) is built by several threads,
// each summing its own group's normals; it must still equal a full upload bit for bit,
// at every boundary between groups.
TEST_CASE("Vertex patch: a patch of hundreds of leaves, built in parallel, equals a full upload",
          "[core][bvh]") {
    cumadh::MultiresMesh multires(cumadh::makeQuadSphere(8));
    REQUIRE(multires.addLevel().status == cumadh::AddLevelStatus::Added);
    REQUIRE(multires.addLevel().status == cumadh::AddLevelStatus::Added);
    Mesh level = multires.active();
    const auto base = std::make_shared<const cumadh::BaseBvh>(multires.base());
    const std::shared_ptr<LevelBvh> bvh = LevelBvh::build(base, multires.base(), level, 2, 8);
    REQUIRE(bvh);
    Buffers gpu = fullUpload(level, *bvh);

    std::vector<uint32_t> moved;
    dab(level, *bvh, level.positions[0], 1.2f, moved); // most of the sphere
    const std::vector<uint32_t> dirty = bvh->takeDirtyLeaves();
    const VertexPatch patch = makeVertexPatch(level, *bvh, dirty);
    REQUIRE(patch.ranges.size() > 2 * 64); // carried leaves: past the 64-leaf parallel threshold
    apply(gpu, patch);
    const Buffers expected = fullUpload(level, *bvh);
    CHECK(sameBits(gpu.positions, expected.positions));
    CHECK(sameBits(gpu.normals, expected.normals));
}

// ADR-014: a freeze write marks the leaves owning the vertices dirty, and the patch of
// those leaves carries the mask for the overlay (render::GpuMesh's freeze stream).
TEST_CASE("Vertex patch: a freeze write is patched with its mask values", "[core][bvh][freeze]") {
    cumadh::MultiresMesh multires(cumadh::makeQuadSphere(4));
    REQUIRE(multires.addLevel().status == cumadh::AddLevelStatus::Added);
    LevelBvh* bvh = multires.levelBvh(1);
    REQUIRE(bvh != nullptr);
    bvh->takeDirtyLeaves();
    const std::vector<uint32_t> frozen{0, 7, 40};
    REQUIRE(multires.setFreeze(1, frozen, std::vector<float>{1.0f, 0.5f, 0.25f}));
    const std::vector<uint32_t> dirty = bvh->takeDirtyLeaves();
    CHECK(dirty == bvh->leavesOwning(frozen));
    const VertexPatch patch = makeVertexPatch(multires.active(), *bvh, dirty);
    REQUIRE(patch.freeze.size() == patch.positions.size());
    std::size_t seen = 0;
    for (const VertexPatch::Range& range : patch.ranges) {
        for (uint32_t i = 0; i < range.count; ++i) {
            const uint32_t v = bvh->slotVertex()[range.firstSlot + i];
            CHECK(patch.freeze[range.offset + i] == cumadh::freezeAt(multires.active(), v));
            seen += std::count(frozen.begin(), frozen.end(), v);
        }
    }
    CHECK(seen == frozen.size());
    const VertexPatch* both[] = {&patch, &patch};
    CHECK(mergeVertexPatches(both).freeze == patch.freeze);
}
