// Undoable sculpt layer operations (core/undo/layer_commands.h, ADR-013; MUDBOX_PARITY §7):
// the maths of duplicate, merge and opacity, what each reports as changed, and bit-exact
// undo and redo of layer operations mixed with strokes (ADR-010).

#include "core/undo/layer_commands.h"
#include "core/undo/level_commands.h"
#include "core/undo/stroke_delta.h"
#include "core/undo/undo_stack.h"
#include "undo_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <random>
#include <string>

using namespace cumadh;
using namespace cumadh::undo_test;

namespace {

uint32_t addLayer(MultiresMesh& mesh, UndoStack& stack, std::string name = "Layer") {
    auto add = std::make_unique<AddLayerCommand>(mesh, mesh.activeLevel(), std::move(name));
    AddLayerCommand* command = add.get();
    REQUIRE(stack.execute(std::move(add)));
    return command->id();
}

// A stroke of random dabs into `layer` of the active level, pushed on the stack.
void strokeInto(MultiresMesh& mesh, UndoStack& stack, uint32_t layer, std::mt19937& rng) {
    StrokeRecorder recorder(mesh);
    const std::size_t level = mesh.activeLevel();
    REQUIRE(recorder.beginStroke(level, layer));
    std::uniform_real_distribution<float> offset(-0.05f, 0.05f);
    const std::vector<uint32_t> pool = randomVertices(mesh, level, 24, rng);
    for (int d = 0; d < 3; ++d) {
        std::vector<uint32_t> vertices;
        for (const uint32_t v : pool) {
            if (rng() % 2 == 0) {
                vertices.push_back(v);
            }
        }
        recorder.recordBefore(vertices);
        std::vector<Vec3> positions;
        const Vec3 move{offset(rng), offset(rng), offset(rng)};
        for (const uint32_t v : vertices) {
            positions.push_back(mesh.level(level).positions[v] + move);
        }
        REQUIRE(mesh.setPositions(level, vertices, positions, layer));
    }
    if (std::unique_ptr<StrokeDelta> delta = recorder.endStroke()) {
        REQUIRE(stack.push(std::move(delta)));
    }
}

void fillLayer(MultiresMesh& mesh, uint32_t layer, std::span<const uint32_t> vertices, Vec3 move) {
    const std::size_t level = mesh.activeLevel();
    std::vector<Vec3> positions;
    for (const uint32_t v : vertices) {
        positions.push_back(mesh.level(level).positions[v] + move);
    }
    REQUIRE(mesh.setPositions(level, vertices, positions, layer));
}

std::vector<uint32_t> firstVertices(uint32_t count, uint32_t from = 0) {
    std::vector<uint32_t> vertices(count);
    for (uint32_t i = 0; i < count; ++i) {
        vertices[i] = from + i;
    }
    return vertices;
}

std::vector<uint32_t> changedBy(const Command& command) {
    std::vector<MeshChange> changes;
    command.collectChanges(changes);
    REQUIRE(changes.size() == 1);
    return {changes[0].vertices.begin(), changes[0].vertices.end()};
}

} // namespace

TEST_CASE("Opacity and visibility recompute exactly the layer's vertices", "[undo][layers]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    const uint32_t id = addLayer(mesh, stack);
    const std::vector<uint32_t> vertices = firstVertices(30, 40);
    fillLayer(mesh, id, vertices, Vec3{0.0f, 0.03f, 0.0f});
    const std::vector<Vec3> full = mesh.level(2).positions;

    auto half = LayerPropertyCommand::opacity(mesh, 2, id, 0.5f);
    const LayerPropertyCommand* halfCommand = half.get();
    REQUIRE(stack.execute(std::move(half)));
    CHECK(changedBy(*halfCommand) == vertices);
    const MultiresLevel& level = mesh.levelData(2);
    for (uint32_t v = 0; v < full.size(); ++v) {
        const bool inLayer = std::binary_search(vertices.begin(), vertices.end(), v);
        CHECK(sameBits(std::span<const Vec3>(&level.mesh->positions[v], 1),
                       std::span<const Vec3>(&full[v], 1)) == !inLayer);
    }
    // Opacity -1 inverts the layer (MUDBOX_PARITY §7 "negative inverts").
    REQUIRE(stack.execute(LayerPropertyCommand::opacity(mesh, 2, id, -1.0f)));
    for (const uint32_t v : vertices) {
        const Vec3 up = full[v] - level.smoothed[v];
        const Vec3 down = level.mesh->positions[v] - level.smoothed[v];
        CHECK(length(up + down) < 1e-5f);
    }
    // Hidden: every vertex back to the base detail alone.
    auto hide = LayerPropertyCommand::visible(mesh, 2, id, false);
    const LayerPropertyCommand* hideCommand = hide.get();
    REQUIRE(stack.execute(std::move(hide)));
    CHECK(changedBy(*hideCommand) == vertices);
    for (const uint32_t v : vertices) {
        CHECK(level.mesh->positions[v] == level.smoothed[v] + level.frames[v].toWorld(level.detail[v]));
    }
    // A property already at its value records nothing.
    CHECK_FALSE(stack.execute(LayerPropertyCommand::visible(mesh, 2, id, false)));
    // A hidden layer's opacity changes no vertex.
    auto quiet = LayerPropertyCommand::opacity(mesh, 2, id, 0.3f);
    const LayerPropertyCommand* quietCommand = quiet.get();
    REQUIRE(stack.execute(std::move(quiet)));
    CHECK(changedBy(*quietCommand).empty());
}

TEST_CASE("Duplicate doubles a layer's effect; delete and undo put it back", "[undo][layers]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    const uint32_t id = addLayer(mesh, stack, "Wrinkles");
    const std::vector<uint32_t> vertices = firstVertices(20);
    fillLayer(mesh, id, vertices, Vec3{0.02f, 0.0f, 0.0f});
    const MultiresMesh once = mesh;

    auto duplicate = std::make_unique<DuplicateLayerCommand>(mesh, 2, id, "Wrinkles copy");
    DuplicateLayerCommand* command = duplicate.get();
    REQUIRE(stack.execute(std::move(duplicate)));
    const LayerStack& layers = mesh.layers(2);
    REQUIRE(layers.layers.size() == 2);
    CHECK(layers.layers[1].id == command->id());
    CHECK(layers.layers[1].name == "Wrinkles copy");
    const MultiresLevel& level = mesh.levelData(2);
    for (const uint32_t v : vertices) {
        const Vec3 o = layers.layers[0].offsets.at(v);
        CHECK(layers.layers[1].offsets.at(v) == o);
        CHECK(level.mesh->positions[v] ==
              level.smoothed[v] + level.frames[v].toWorld((level.detail[v] + o) + o));
    }
    REQUIRE(stack.execute(std::make_unique<DeleteLayerCommand>(mesh, 2, id))); // the original, below the copy
    CHECK(layers.layers.size() == 1);
    REQUIRE(stack.undo());
    REQUIRE(layers.layers.size() == 2); // the deleted layer back in its place, below the copy
    CHECK(layers.layers[0].id == id);
    CHECK(layers.layers[1].id == command->id());
    REQUIRE(stack.undo());
    requireSameRaw(mesh, once);
}

TEST_CASE("Merge down bakes both opacities into the lower layer; into the base detail it keeps every bit",
          "[undo][layers]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    const uint32_t lower = addLayer(mesh, stack, "Lower");
    const uint32_t upper = addLayer(mesh, stack, "Upper");
    fillLayer(mesh, lower, firstVertices(20, 0), Vec3{0.0f, 0.0f, 0.02f});
    fillLayer(mesh, upper, firstVertices(20, 10), Vec3{0.01f, 0.0f, 0.0f});
    REQUIRE(stack.execute(LayerPropertyCommand::opacity(mesh, 2, lower, 0.5f)));
    REQUIRE(stack.execute(LayerPropertyCommand::opacity(mesh, 2, upper, 0.25f)));
    const MultiresMesh before = mesh;
    const LayerStack& was = before.layers(2);

    // Refused while the lower layer is locked.
    REQUIRE(stack.execute(LayerPropertyCommand::locked(mesh, 2, lower, true)));
    CHECK_FALSE(stack.execute(std::make_unique<MergeLayerDownCommand>(mesh, 2, upper)));
    REQUIRE(stack.undo());

    auto merge = std::make_unique<MergeLayerDownCommand>(mesh, 2, upper);
    const MergeLayerDownCommand* command = merge.get();
    REQUIRE(stack.execute(std::move(merge)));
    CHECK(changedBy(*command) == firstVertices(30, 0));
    const LayerStack& layers = mesh.layers(2);
    REQUIRE(layers.layers.size() == 1);
    const SculptLayer& merged = layers.layers[0];
    CHECK(merged.id == lower);
    CHECK(merged.name == "Lower");
    CHECK(merged.opacity == 1.0f);
    for (uint32_t v = 0; v < 30; ++v) {
        const Vec3 a = was.find(lower)->offsets.at(v);
        const Vec3 b = was.find(upper)->offsets.at(v);
        const Vec3 expected = isNonZero(a) ? (isNonZero(b) ? a * 0.5f + b * 0.25f : a * 0.5f) : b * 0.25f;
        CHECK(merged.offsets.at(v) == expected);
        // What is seen is the same up to the regrouped sum's rounding.
        CHECK(length(mesh.level(2).positions[v] - before.level(2).positions[v]) < 1e-6f);
    }
    // Into the base detail: the finals keep their bits.
    const MultiresMesh beforeBase = mesh;
    REQUIRE(stack.execute(std::make_unique<MergeLayerDownCommand>(mesh, 2, lower)));
    CHECK(mesh.layers(2).layers.empty());
    CHECK(sameBits(mesh.level(2).positions, beforeBase.level(2).positions));
    for (uint32_t v = 0; v < 30; ++v) {
        const Vec3 o = beforeBase.layers(2).layers[0].offsets.at(v);
        const Vec3 detail = beforeBase.levelData(2).detail[v];
        CHECK(mesh.levelData(2).detail[v] == (isNonZero(o) ? detail + o * 1.0f : detail));
    }
    REQUIRE(stack.undo());
    requireSameRaw(mesh, beforeBase);
    REQUIRE(stack.undo());
    requireSameRaw(mesh, before);
}

TEST_CASE("Moving a layer reorders the sum; a move past either end is refused", "[undo][layers]") {
    MultiresMesh mesh = makeMesh(1);
    UndoStack stack;
    const uint32_t a = addLayer(mesh, stack, "A");
    const uint32_t b = addLayer(mesh, stack, "B");
    CHECK_FALSE(stack.execute(std::make_unique<MoveLayerCommand>(mesh, 1, b, +1)));
    CHECK_FALSE(stack.execute(std::make_unique<MoveLayerCommand>(mesh, 1, a, -1)));
    REQUIRE(stack.execute(std::make_unique<MoveLayerCommand>(mesh, 1, a, +1)));
    CHECK(mesh.layers(1).layers[0].id == b);
    CHECK(mesh.layers(1).layers[1].id == a);
    REQUIRE(stack.undo());
    CHECK(mesh.layers(1).layers[0].id == a);
}

TEST_CASE("Deleting a level deletes its layers, and undo brings them back", "[undo][layers]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    const uint32_t id = addLayer(mesh, stack);
    fillLayer(mesh, id, firstVertices(15), Vec3{0.0f, 0.02f, 0.0f});
    const MultiresMesh before = mesh;
    REQUIRE(mesh.setActiveLevel(1));
    REQUIRE(stack.execute(std::make_unique<DeleteHighestLevelCommand>(mesh)));
    CHECK(mesh.levelCount() == 2);
    REQUIRE(stack.undo());
    REQUIRE(mesh.setActiveLevel(2));
    requireSameMesh(mesh, before);

    // Delete Lower Levels makes level 2 the base, which has no layers.
    REQUIRE(stack.execute(std::make_unique<DeleteLowerLevelsCommand>(mesh)));
    CHECK(mesh.layers(0).layers.empty());
    REQUIRE(stack.undo());
    requireSameRaw(mesh, before);
}

// ADR-010 for layers: 50 random layer operations and strokes into random layers (and the
// base detail) on two levels, undone as a whole and redone as a whole, bit for bit.
TEST_CASE("Undoing 50 mixed layer operations and strokes is bit-exact, and so is redoing them",
          "[undo][layers]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    std::mt19937 rng(20261001);
    REQUIRE(mesh.setActiveLevel(1));
    const MultiresMesh start = mesh;
    std::vector<MultiresMesh> states{start}; // states[i]: after the first i commands

    int operations = 0;
    int strokes = 0;
    int kinds[9] = {};
    // At least 50, and on until every kind has run: the strokes draw from a standard
    // distribution, so the sequence differs between standard libraries (libc++ reached 50
    // without a Merge Down). The cap only stops a broken command from looping for ever.
    const auto everyKind = [&kinds] {
        return std::all_of(kinds + 2, kinds + 9, [](int n) { return n > 0; });
    };
    while (operations + strokes < 50 || (!everyKind() && operations + strokes < 500)) {
        if (stack.count() > states.size() - 1) {
            states.push_back(mesh);
        }
        if (rng() % 8 == 0) {
            REQUIRE(mesh.setActiveLevel(1 + rng() % 2)); // not undoable
        }
        const std::size_t level = mesh.activeLevel();
        const std::vector<SculptLayer>& layers = mesh.layers(level).layers;
        const unsigned roll = rng() % 9;
        if (layers.empty() || roll == 0) {
            addLayer(mesh, stack, "L" + std::to_string(operations));
            ++operations;
            ++kinds[0];
            continue;
        }
        const uint32_t id = layers[rng() % layers.size()].id;
        std::unique_ptr<Command> command;
        switch (roll) {
        case 1: {
            const bool writable = layerWriteRefusal(mesh.layers(level), id) == LayerRefusal::None;
            strokeInto(mesh, stack, writable ? id : kBaseDetail, rng);
            ++strokes;
            ++kinds[1];
            continue;
        }
        case 2:
            command = LayerPropertyCommand::opacity(mesh, level, id, float(int(rng() % 21) - 5) / 10.0f);
            break;
        case 3:
            command = LayerPropertyCommand::visible(mesh, level, id, !mesh.layers(level).find(id)->visible);
            break;
        case 4:
            command = LayerPropertyCommand::locked(mesh, level, id, !mesh.layers(level).find(id)->locked);
            break;
        case 5: command = std::make_unique<DuplicateLayerCommand>(mesh, level, id, "copy"); break;
        case 6: command = std::make_unique<MoveLayerCommand>(mesh, level, id, rng() % 2 == 0 ? 1 : -1); break;
        case 7: command = std::make_unique<MergeLayerDownCommand>(mesh, level, id); break;
        default:
            command = rng() % 2 == 0
                          ? std::unique_ptr<Command>(std::make_unique<DeleteLayerCommand>(mesh, level, id))
                          : LayerPropertyCommand::rename(mesh, level, id, "renamed");
            break;
        }
        if (stack.execute(std::move(command))) {
            ++operations;
            ++kinds[roll];
        }
    }
    CHECK(strokes >= 5);
    for (int kind = 2; kind < 9; ++kind) {
        INFO("operation kind " << kind);
        CHECK(kinds[kind] > 0); // the seed exercises every kind
    }
    if (stack.count() > states.size() - 1) {
        states.push_back(mesh);
    }
    REQUIRE(states.size() == stack.count() + 1);
    // Every state on the way back and forth, not only the ends: a wrong layer order or
    // next id in the middle of the history may be undone again before the end.
    for (std::size_t i = stack.count(); i > 0; --i) {
        INFO("undoing command " << i);
        REQUIRE(stack.undo());
        requireSameMesh(mesh, states[i - 1]);
    }
    requireSameMesh(mesh, start);
    for (std::size_t i = 1; i < states.size(); ++i) {
        INFO("redoing command " << i);
        REQUIRE(stack.redo());
        requireSameMesh(mesh, states[i]);
    }
}

TEST_CASE("Strokes into different layers are never merged by the history's memory cap", "[undo][layers]") {
    MultiresMesh mesh = makeMesh(1);
    UndoStack stack;
    const uint32_t a = addLayer(mesh, stack, "A");
    std::mt19937 rng(7);
    strokeInto(mesh, stack, a, rng);
    strokeInto(mesh, stack, kBaseDetail, rng);
    strokeInto(mesh, stack, a, rng);
    const auto& first = dynamic_cast<const StrokeDelta&>(stack.command(1));
    const auto& second = dynamic_cast<const StrokeDelta&>(stack.command(2));
    const auto& third = dynamic_cast<const StrokeDelta&>(stack.command(3));
    CHECK(first.layer() == a);
    CHECK(second.layer() == kBaseDetail);
    CHECK(first.coalescedWith(second) == nullptr);
    CHECK(first.coalescedWith(third) != nullptr);
}

// MultiresUndoAccess::refreshFinals (what every layer command ends with) must treat the
// recomputed finals as written: the levels above re-smooth from them, and the BVH
// leaves owning them are re-uploaded. Without that the level above kept the hidden
// layer's shape and the viewport the old positions (M3 review's surviving mutant
// "refreshFinals_not_written").
TEST_CASE("A layer command makes the levels above stale and marks the vertices' BVH leaves dirty",
          "[undo][layers]") {
    MultiresMesh mesh = makeMesh(3);
    REQUIRE(mesh.setActiveLevel(2));
    UndoStack stack;
    const uint32_t id = addLayer(mesh, stack);
    const std::vector<uint32_t> vertices = firstVertices(30, 40);
    fillLayer(mesh, id, vertices, Vec3{0.0f, 0.03f, 0.0f});
    REQUIRE(mesh.updateThrough(3));
    REQUIRE(mesh.isCurrent(3));
    LevelBvh* bvh = mesh.levelBvh(2);
    REQUIRE(bvh != nullptr);
    bvh->takeDirtyLeaves();
    const std::vector<Vec3> above = mesh.level(3).positions;

    REQUIRE(stack.execute(LayerPropertyCommand::visible(mesh, 2, id, false)));
    CHECK_FALSE(mesh.isCurrent(3));
    CHECK(bvh->takeDirtyLeaves() == bvh->leavesOwning(vertices));

    // Level 3 re-smooths from the new finals, exactly as a full re-smoothing does.
    MultiresMesh full = mesh;
    full.setPartialResmoothing(false);
    REQUIRE(mesh.updateThrough(3));
    REQUIRE(full.updateThrough(3));
    CHECK(sameBits(mesh.level(3).positions, full.level(3).positions));
    CHECK_FALSE(sameBits(mesh.level(3).positions, above));
}
