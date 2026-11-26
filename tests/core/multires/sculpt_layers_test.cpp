// Sculpt layers of a level (core/multires/sculpt_layers.h, ADR-013; PRD M3; MUDBOX_PARITY
// §7): sparse storage, the layered final position, brush writes into a layer, the
// refusals, and PRD M3 "Editing level 1 with a layer at level 5 preserves the layer's
// detail" (the numeric half).

#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/multires/sculpt_layers.h"
#include "core/undo/layer_commands.h"
#include "core/undo/multires_access.h"
#include "core/undo/stroke_delta.h"
#include "core/undo/undo_stack.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <memory>
#include <numeric>
#include <vector>

using namespace cumadh;

namespace {

MultiresMesh sphereWithLevels(int levels, uint32_t segments = 2) {
    MultiresMesh mesh(makeQuadSphere(segments));
    for (int i = 0; i < levels; ++i) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
    return mesh;
}

// Adds a layer to the active level through its command and returns its id.
uint32_t addLayer(MultiresMesh& mesh, UndoStack& stack, const char* name = "Layer") {
    auto add = std::make_unique<AddLayerCommand>(mesh, mesh.activeLevel(), name);
    AddLayerCommand* command = add.get();
    REQUIRE(stack.execute(std::move(add)));
    return command->id();
}

bool sameBits(Vec3 a, Vec3 b) { return std::memcmp(&a, &b, sizeof(Vec3)) == 0; }

// Moves `vertices` of the active level by `offset` into `layer`, as a stroke does.
void push(MultiresMesh& mesh, std::span<const uint32_t> vertices, Vec3 offset, uint32_t layer) {
    const std::size_t k = mesh.activeLevel();
    std::vector<Vec3> positions;
    for (const uint32_t v : vertices) {
        positions.push_back(mesh.level(k).positions[v] + offset);
    }
    REQUIRE(mesh.setPositions(k, vertices, positions, layer));
}

std::vector<uint32_t> range(uint32_t first, uint32_t count) {
    std::vector<uint32_t> vertices(count);
    std::iota(vertices.begin(), vertices.end(), first);
    return vertices;
}

// Every final of level k equals levelFinal of its stored state, bit for bit.
void requireCanonical(const MultiresMesh& mesh, std::size_t k) {
    const MultiresLevel& level = mesh.levelData(k);
    for (uint32_t v = 0; v < level.mesh->positions.size(); ++v) {
        if (!sameBits(level.mesh->positions[v], levelFinal(level, v))) {
            FAIL("vertex " << v << " is not canonical");
        }
    }
}

} // namespace

TEST_CASE("Sparse layer offsets allocate blocks on first write and read zero elsewhere", "[core][layers]") {
    SparseOffsets offsets(1000);
    CHECK(offsets.allocatedBlocks() == 0);
    CHECK(offsets.at(999) == Vec3{});
    offsets.write(130) = Vec3{1, 2, 3};
    offsets.write(131) = Vec3{0, 0, 0}; // allocated but zero: not an influence
    offsets.write(999) = Vec3{0, 0, -1};
    CHECK(offsets.allocatedBlocks() == 2); // blocks 2 and 15 of 64 vertices
    CHECK(offsets.at(130) == Vec3{1, 2, 3});
    CHECK(offsets.at(129) == Vec3{});
    CHECK(offsets.nonZeroVertices() == std::vector<uint32_t>{130, 999});

    // ADR-013's memory case: an untouched layer on a 5 M-vertex level costs its block
    // table only, and a layer written everywhere about what a dense array does.
    const SparseOffsets untouched(5'000'000);
    CHECK(untouched.byteSize() < 400'000);
    SparseOffsets full(100'000);
    for (uint32_t v = 0; v < 100'000; ++v) {
        full.write(v) = Vec3{1, 0, 0};
    }
    CHECK(full.byteSize() < std::size_t{100'000} * sizeof(Vec3) * 105 / 100 + 4096 * 64);
}

TEST_CASE("A large layer lists its non-zero vertices in ascending order, as a small one does",
          "[core][layers]") {
    // 3 M vertices: the chunks of blocks are counted and filled on several threads.
    constexpr uint32_t kCount = 3'000'017; // 46 875 full blocks and a partial one
    SparseOffsets offsets(kCount);
    std::vector<uint32_t> expected;
    for (uint32_t v = 0; v < kCount; v += 1 + (v * 7919u) % 97u) { // uneven gaps, many empty blocks
        if ((v / 64) % 5 == 3) {
            offsets.write(v) = Vec3{}; // allocated, zero: not listed
            continue;
        }
        offsets.write(v) = Vec3{0.0f, 1.0f, 0.0f};
        expected.push_back(v);
    }
    offsets.write(kCount - 1) = Vec3{1.0f, 0.0f, 0.0f}; // the last, partial block
    if (expected.back() != kCount - 1) {
        expected.push_back(kCount - 1);
    }
    CHECK(offsets.nonZeroVertices() == expected);
}

TEST_CASE("A level's final is smoothed + frame * (detail + visible layers x opacity), in stack order",
          "[core][layers]") {
    MultiresMesh mesh = sphereWithLevels(2);
    UndoStack stack;
    const uint32_t a = addLayer(mesh, stack, "A");
    const uint32_t b = addLayer(mesh, stack, "B");
    const std::vector<uint32_t> vertices = range(10, 40);
    push(mesh, vertices, Vec3{0.01f, 0.02f, 0.03f}, kBaseDetail);
    push(mesh, vertices, Vec3{0.0f, 0.05f, 0.0f}, a);
    push(mesh, vertices, Vec3{0.0f, 0.0f, -0.02f}, b);
    REQUIRE(stack.execute(LayerPropertyCommand::opacity(mesh, 2, b, 0.5f)));

    const MultiresLevel& level = mesh.levelData(2);
    for (const uint32_t v : vertices) {
        const Vec3 la = level.layers.find(a)->offsets.at(v);
        const Vec3 lb = level.layers.find(b)->offsets.at(v);
        const Vec3 total = (level.detail[v] + la * 1.0f) + lb * 0.5f;
        CHECK(sameBits(level.mesh->positions[v], level.smoothed[v] + level.frames[v].toWorld(total)));
    }
    requireCanonical(mesh, 2);

    // Hiding A takes exactly its term out.
    REQUIRE(stack.execute(LayerPropertyCommand::visible(mesh, 2, a, false)));
    for (const uint32_t v : vertices) {
        const Vec3 total = level.detail[v] + level.layers.find(b)->offsets.at(v) * 0.5f;
        CHECK(sameBits(level.mesh->positions[v], level.smoothed[v] + level.frames[v].toWorld(total)));
    }
    requireCanonical(mesh, 2);
}

TEST_CASE("A stroke into a layer lands where it aims at any opacity and stores the change / opacity",
          "[core][layers]") {
    MultiresMesh mesh = sphereWithLevels(2);
    UndoStack stack;
    const uint32_t id = addLayer(mesh, stack);
    REQUIRE(stack.execute(LayerPropertyCommand::opacity(mesh, 2, id, 0.25f)));
    const std::vector<uint32_t> vertices = range(0, 30);
    const std::vector<Vec3> before(mesh.level(2).positions.begin(), mesh.level(2).positions.begin() + 30);
    const std::vector<Vec3> detailBefore(mesh.levelData(2).detail.begin(),
                                         mesh.levelData(2).detail.begin() + 30);
    const Vec3 move{0.0f, 0.0f, 0.04f};
    push(mesh, vertices, move, id);

    const MultiresLevel& level = mesh.levelData(2);
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const uint32_t v = vertices[i];
        CHECK(length(level.mesh->positions[v] - (before[i] + move)) < 1e-6f); // where the brush aimed
        CHECK(sameBits(level.detail[v], detailBefore[i]));                    // the base detail untouched
        const Vec3 asked = level.frames[v].toLocal(move);
        CHECK(length(level.layers.find(id)->offsets.at(v) - asked / 0.25f) < 1e-5f); // stored at full weight
    }
    requireCanonical(mesh, 2);
}

TEST_CASE("Base-detail writes keep the layers and are bit-identical to before layers without them",
          "[core][layers]") {
    MultiresMesh plain = sphereWithLevels(2);
    MultiresMesh layered = plain;
    UndoStack stack;
    const uint32_t id = addLayer(layered, stack);
    const std::vector<uint32_t> vertices = range(50, 20);
    push(plain, vertices, Vec3{0.03f, -0.01f, 0.02f}, kBaseDetail);
    push(layered, vertices, Vec3{0.03f, -0.01f, 0.02f}, kBaseDetail); // an empty layer changes nothing
    CHECK(std::memcmp(plain.level(2).positions.data(), layered.level(2).positions.data(),
                      plain.level(2).positions.size() * sizeof(Vec3)) == 0);

    push(layered, vertices, Vec3{0.0f, 0.02f, 0.0f}, id);
    const std::vector<Vec3> layerBefore = [&] {
        std::vector<Vec3> values;
        for (const uint32_t v : vertices) {
            values.push_back(layered.layers(2).find(id)->offsets.at(v));
        }
        return values;
    }();
    push(layered, vertices, Vec3{0.0f, 0.0f, 0.01f}, kBaseDetail);
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        CHECK(sameBits(layered.layers(2).find(id)->offsets.at(vertices[i]), layerBefore[i]));
    }
    requireCanonical(layered, 2);
}

TEST_CASE("Locked, hidden and transparent layers refuse brush writes; the base has no layers",
          "[core][layers]") {
    MultiresMesh mesh = sphereWithLevels(1);
    UndoStack stack;
    const uint32_t id = addLayer(mesh, stack);
    const std::vector<uint32_t> vertices = range(0, 8);
    const std::vector<Vec3> positions(8, Vec3{1, 1, 1});
    const std::vector<Vec3> before = mesh.level(1).positions;
    StrokeRecorder recorder(mesh);

    REQUIRE(stack.execute(LayerPropertyCommand::locked(mesh, 1, id, true)));
    CHECK(layerWriteRefusal(mesh.layers(1), id) == LayerRefusal::Locked);
    CHECK_FALSE(mesh.setPositions(1, vertices, positions, id));
    CHECK_FALSE(recorder.beginStroke(1, id));
    REQUIRE(stack.execute(LayerPropertyCommand::locked(mesh, 1, id, false)));

    REQUIRE(stack.execute(LayerPropertyCommand::visible(mesh, 1, id, false)));
    CHECK(layerWriteRefusal(mesh.layers(1), id) == LayerRefusal::Hidden);
    CHECK_FALSE(mesh.setPositions(1, vertices, positions, id));
    REQUIRE(stack.execute(LayerPropertyCommand::visible(mesh, 1, id, true)));

    REQUIRE(stack.execute(LayerPropertyCommand::opacity(mesh, 1, id, 0.001f)));
    CHECK(layerWriteRefusal(mesh.layers(1), id) == LayerRefusal::Transparent);
    CHECK_FALSE(mesh.setPositions(1, vertices, positions, id));

    CHECK(layerWriteRefusal(mesh.layers(1), 999) == LayerRefusal::Missing);
    CHECK_FALSE(mesh.setPositions(1, vertices, positions, 999));
    CHECK(mesh.level(1).positions == before); // nothing moved

    // Level 0 takes no layer, and has no layer stack to add to.
    REQUIRE(mesh.setActiveLevel(0));
    CHECK_FALSE(stack.execute(std::make_unique<AddLayerCommand>(mesh, 0, "Base layer")));
    CHECK_FALSE(mesh.setPositions(0, vertices, positions, id));
}

// PRD M3 must: "Editing level 1 with a layer at level 5 preserves the layer's detail
// (visual + numeric test)". The numeric half: the layer's stored offsets are bit for bit
// the same after the level-1 edit and the re-smoothing of levels 2-5 it causes, and the
// level-5 finals follow the new smoothed surface with the same layered offsets (each
// final is exactly levelFinal of the new smoothed position and frame).
TEST_CASE("Editing level 1 with a layer at level 5 preserves the layer's detail (numeric)",
          "[core][layers]") {
    for (const bool partial : {true, false}) {
        DYNAMIC_SECTION((partial ? "partial" : "full") << " re-smoothing") {
            // 96 base quads (98 304 at level 5): a small level-1 edit re-smooths only part
            // of the levels above, so the partial path is exercised too.
            MultiresMesh mesh = sphereWithLevels(5, 4);
            mesh.setPartialResmoothing(partial);
            UndoStack stack;
            const uint32_t id = addLayer(mesh, stack, "Detail");
            // Ripples into the layer over the whole level.
            const Mesh& level5 = mesh.level(5);
            std::vector<uint32_t> all(level5.positions.size());
            std::iota(all.begin(), all.end(), 0u);
            std::vector<Vec3> rippled(all.size());
            for (std::size_t v = 0; v < all.size(); ++v) {
                const Vec3 p = level5.positions[v];
                rippled[v] = p + mesh.levelData(5).frames[v].normal * (0.01f * std::sin(40.0f * p.x));
            }
            REQUIRE(mesh.setPositions(5, all, rippled, id));
            const SparseOffsets layerBefore = mesh.layers(5).find(id)->offsets;
            const std::vector<Vec3> smoothedBefore = mesh.levelData(5).smoothed;
            const std::vector<Vec3> finalsBefore = level5.positions;

            // Edit level 1: pull a patch of it outwards.
            REQUIRE(mesh.setActiveLevel(1));
            std::vector<uint32_t> patch;
            for (uint32_t v = 0; v < mesh.level(1).positions.size(); ++v) {
                if (length(mesh.level(1).positions[v] - mesh.level(1).positions[0]) < 0.3f) {
                    patch.push_back(v);
                }
            }
            std::vector<Vec3> pulled;
            for (const uint32_t v : patch) {
                pulled.push_back(mesh.level(1).positions[v] * 1.2f);
            }
            REQUIRE(mesh.setPositions(1, patch, pulled));
            REQUIRE(mesh.setActiveLevel(5));

            const MultiresLevel& after = mesh.levelData(5);
            const SculptLayer& layer = *after.layers.find(id);
            std::size_t moved = 0;
            for (uint32_t v = 0; v < after.mesh->positions.size(); ++v) {
                if (!sameBits(layer.offsets.at(v), layerBefore.at(v))) {
                    FAIL("layer offset of vertex " << v << " changed");
                }
                if (!sameBits(after.mesh->positions[v], levelFinal(after, v))) {
                    FAIL("final of vertex " << v << " does not follow the new smoothed surface");
                }
                if (!sameBits(after.smoothed[v], smoothedBefore[v])) {
                    ++moved;
                    CHECK(!sameBits(after.mesh->positions[v], finalsBefore[v]));
                    // The layer's displacement is the same in the vertex's new frame.
                    const Vec3 local = after.frames[v].toLocal(after.mesh->positions[v] - after.smoothed[v]);
                    CHECK(length(local - (after.detail[v] + layer.offsets.at(v))) < 1e-5f);
                }
            }
            CHECK(moved > 1000); // the edit reached level 5
            if (partial) {
                CHECK(mesh.resmoothStats().partialLevels >= 4); // levels 2-5 in part, not in full
            }
        }
    }
}
