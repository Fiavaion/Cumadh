// Stroke deltas and their recorder (core/undo/stroke_delta.h, ADR-010).

#include "core/undo/stroke_delta.h"
#include "core/undo/undo_stack.h"
#include "undo_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <random>
#include <vector>

using namespace cumadh;
using namespace cumadh::undo_test;

TEST_CASE("A stroke keeps each vertex's value from before the stroke, however many dabs touch it", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    const MultiresMesh start = mesh;
    StrokeRecorder recorder(mesh);
    REQUIRE(recorder.beginStroke(1));
    const std::vector<uint32_t> first{3, 5, 8};
    const std::vector<uint32_t> second{5, 8, 13}; // 5 and 8 again, already moved
    dab(mesh, recorder, 1, first, Vec3{0.1f, 0, 0});
    dab(mesh, recorder, 1, second, Vec3{0, 0.1f, 0});
    dab(mesh, recorder, 1, first, Vec3{0, 0, 0.1f});
    CHECK(recorder.touchedCount() == 4);
    std::unique_ptr<StrokeDelta> delta = recorder.endStroke();
    REQUIRE(delta != nullptr);
    CHECK_FALSE(recorder.recording());

    CHECK(std::vector<uint32_t>(delta->vertices().begin(), delta->vertices().end()) ==
          std::vector<uint32_t>{3, 5, 8, 13});
    const MultiresLevel& original = start.levelData(1);
    for (std::size_t i = 0; i < delta->vertices().size(); ++i) {
        CHECK(delta->before()[i] == original.detail[delta->vertices()[i]]); // detail, not position
    }

    const MultiresMesh end = mesh;
    delta->undo();
    requireSameMesh(mesh, start);
    delta->redo();
    requireSameMesh(mesh, end);
}

TEST_CASE("A stroke on the base records final positions", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    REQUIRE(mesh.setActiveLevel(0));
    const MultiresMesh start = mesh;
    StrokeRecorder recorder(mesh);
    REQUIRE(recorder.beginStroke(0));
    const std::vector<uint32_t> vertices{0, 1};
    dab(mesh, recorder, 0, vertices, Vec3{0.2f, 0, 0});
    std::unique_ptr<StrokeDelta> delta = recorder.endStroke();
    REQUIRE(delta != nullptr);
    CHECK(delta->before()[0] == start.level(0).positions[0]);
    CHECK(delta->after()[0] == mesh.level(0).positions[0]);
    CHECK_FALSE(mesh.isCurrent(1));
    delta->undo();
    requireSameMesh(mesh, start);
}

TEST_CASE("endStroke leaves the touched finals derived from their offsets", "[undo]") {
    MultiresMesh mesh = makeMesh(2);
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(3);
    std::unique_ptr<StrokeDelta> delta = randomStroke(mesh, recorder, rng);
    REQUIRE(delta != nullptr);
    const MultiresLevel& level = mesh.levelData(2);
    for (const uint32_t v : delta->vertices()) {
        const Vec3 derived = MultiresUndoAccess::canonicalFinal(level, v);
        CHECK(sameBits(std::span<const Vec3>(&level.mesh->positions[v], 1),
                       std::span<const Vec3>(&derived, 1)));
    }
}

TEST_CASE("The recorder refuses what setPositions refuses and clears between strokes", "[undo]") {
    MultiresMesh mesh = makeMesh(2);
    StrokeRecorder recorder(mesh);
    CHECK_FALSE(recorder.beginStroke(3)); // no such level
    REQUIRE(mesh.setActiveLevel(1));
    const std::vector<uint32_t> one{0};
    REQUIRE(mesh.setPositions(1, one, std::vector<Vec3>{Vec3{1, 1, 1}}));
    CHECK_FALSE(recorder.beginStroke(2));   // stale
    CHECK(recorder.endStroke() == nullptr); // not recording

    REQUIRE(recorder.beginStroke(1));
    CHECK_FALSE(recorder.beginStroke(1)); // already recording
    const std::vector<uint32_t> outOfRange{0, 1u << 30};
    recorder.recordBefore(outOfRange);
    CHECK(recorder.touchedCount() == 1);
    CHECK(recorder.endStroke() != nullptr);

    REQUIRE(recorder.beginStroke(1));
    CHECK(recorder.endStroke() == nullptr); // nothing touched
    REQUIRE(recorder.beginStroke(1));
    recorder.recordBefore(one); // seen again in a new stroke: recorded again
    CHECK(recorder.touchedCount() == 1);
}

TEST_CASE("A stroke delta's size is its object plus four bytes per vertex and two offsets", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    StrokeRecorder recorder(mesh);
    REQUIRE(recorder.beginStroke(1));
    std::vector<uint32_t> vertices(40);
    for (uint32_t i = 0; i < 40; ++i) {
        vertices[i] = i;
    }
    dab(mesh, recorder, 1, vertices, Vec3{0, 0, 0.01f});
    std::unique_ptr<StrokeDelta> delta = recorder.endStroke();
    REQUIRE(delta != nullptr);
    CHECK(delta->byteSize() == sizeof(StrokeDelta) + 40 * (sizeof(uint32_t) + 2 * sizeof(Vec3)));

    UndoStack stack;
    const std::size_t bytes = delta->byteSize();
    stack.push(std::move(delta));
    CHECK(stack.totalBytes() == bytes);
}

TEST_CASE("Undoing a stroke shows its level, and reports the vertices it moved", "[undo]") {
    MultiresMesh mesh = makeMesh(2);
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(11);
    UndoStack stack;
    std::vector<MeshChange> changes;
    stack.setListener([&changes](UndoEvent event, const Command* command) {
        if (event == UndoEvent::Undone || event == UndoEvent::Redone) {
            changes.clear();
            command->collectChanges(changes);
        }
    });
    std::unique_ptr<StrokeDelta> delta = randomStroke(mesh, recorder, rng);
    const std::vector<uint32_t> moved(delta->vertices().begin(), delta->vertices().end());
    stack.push(std::move(delta));

    REQUIRE(mesh.setActiveLevel(0)); // look elsewhere, then undo
    REQUIRE(stack.undo());
    CHECK(mesh.activeLevel() == 2);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].mesh == &mesh);
    CHECK(changes[0].level == 2);
    CHECK_FALSE(changes[0].topology);
    CHECK(std::vector<uint32_t>(changes[0].vertices.begin(), changes[0].vertices.end()) == moved);
}

TEST_CASE("Strokes on one level coalesce into one with the oldest before and newest after values", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    const MultiresMesh start = mesh;
    StrokeRecorder recorder(mesh);
    REQUIRE(recorder.beginStroke(1));
    dab(mesh, recorder, 1, std::vector<uint32_t>{1, 2, 3}, Vec3{0.1f, 0, 0});
    std::unique_ptr<StrokeDelta> older = recorder.endStroke();
    REQUIRE(recorder.beginStroke(1));
    dab(mesh, recorder, 1, std::vector<uint32_t>{2, 3, 4}, Vec3{0, 0.1f, 0});
    std::unique_ptr<StrokeDelta> newer = recorder.endStroke();
    const MultiresMesh end = mesh;

    std::unique_ptr<Command> merged = older->coalescedWith(*newer);
    REQUIRE(merged != nullptr);
    const auto& stroke = dynamic_cast<const StrokeDelta&>(*merged);
    CHECK(std::vector<uint32_t>(stroke.vertices().begin(), stroke.vertices().end()) ==
          std::vector<uint32_t>{1, 2, 3, 4});
    CHECK(stroke.byteSize() == sizeof(StrokeDelta) + 4 * (sizeof(uint32_t) + 2 * sizeof(Vec3)));
    merged->undo();
    requireSameMesh(mesh, start);
    merged->redo();
    requireSameMesh(mesh, end);

    // Another level or another mesh does not merge.
    MultiresMesh other = makeMesh(1);
    StrokeRecorder otherRecorder(other);
    REQUIRE(otherRecorder.beginStroke(1));
    dab(other, otherRecorder, 1, std::vector<uint32_t>{1}, Vec3{0.1f, 0, 0});
    CHECK(older->coalescedWith(*otherRecorder.endStroke()) == nullptr);
    REQUIRE(mesh.setActiveLevel(0));
    REQUIRE(recorder.beginStroke(0));
    dab(mesh, recorder, 0, std::vector<uint32_t>{1}, Vec3{0.1f, 0, 0});
    CHECK(older->coalescedWith(*recorder.endStroke()) == nullptr);
}

TEST_CASE("Under the memory cap, overlapping strokes merge and the first state stays reachable", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    const MultiresMesh start = mesh;
    StrokeRecorder recorder(mesh);
    const std::vector<uint32_t> region{4, 5, 6, 7, 8, 9};
    const std::size_t strokeBytes =
        sizeof(StrokeDelta) + region.size() * (sizeof(uint32_t) + 2 * sizeof(Vec3));
    UndoStack stack(3 * strokeBytes);
    for (int i = 0; i < 10; ++i) { // ten strokes over the same vertices
        REQUIRE(recorder.beginStroke(1));
        dab(mesh, recorder, 1, region, Vec3{0.01f, 0.02f, 0.03f});
        stack.push(recorder.endStroke());
        CHECK(stack.totalBytes() <= 3 * strokeBytes);
    }
    CHECK(stack.count() == 3);
    CHECK(stack.totalBytes() == 3 * strokeBytes);
    while (stack.undo()) {
    }
    requireSameMesh(mesh, start); // merged, not dropped: the first state is still there
}

// Undo writes are edits for everything that depends on the positions (ADR-010): the BVH
// leaves owning the restored vertices are dirty (the app patches them on the GPU), and
// the levels above re-smooth where the restored vertices reach, as after a brush.
TEST_CASE("Undoing a stroke marks the leaves it restores dirty and re-smooths the levels above locally",
          "[undo]") {
    // A base fine enough that one vertex's reach is well under half of it (else the
    // levels above re-smooth in full).
    MultiresMesh mesh(makeQuadSphere(6));
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    StrokeRecorder recorder(mesh);
    UndoStack stack;
    REQUIRE(mesh.setActiveLevel(1));
    const MultiresMesh start = mesh;
    const std::vector<uint32_t> vertices{7, 8};
    REQUIRE(recorder.beginStroke(1));
    dab(mesh, recorder, 1, vertices, Vec3{0.01f, 0.02f, -0.03f});
    stack.push(recorder.endStroke());
    LevelBvh* bvh = mesh.levelBvh(1);
    REQUIRE(bvh != nullptr);
    bvh->takeDirtyLeaves(); // the stroke's own

    REQUIRE(stack.undo());
    CHECK(bvh->takeDirtyLeaves() == bvh->leavesOwning(vertices));

    const ResmoothStats before = mesh.resmoothStats();
    REQUIRE(mesh.setActiveLevel(2)); // re-smooths level 2 where the undo reached, in part
    CHECK(mesh.resmoothStats().partialLevels == before.partialLevels + 1);
    CHECK(mesh.resmoothStats().fullLevels == before.fullLevels);
    requireSameMesh(mesh, start);
}
