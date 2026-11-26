// Undoable level operations (core/undo/level_commands.h, MUDBOX_PARITY §7): each
// round-trips bit for bit, shows the level in effect, and accounts for what it holds.

#include "core/undo/level_commands.h"
#include "core/undo/undo_stack.h"
#include "undo_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <random>

using namespace cumadh;
using namespace cumadh::undo_test;

namespace {

// Detail on every level, so a restored level cannot pass by being all zeros.
void sculptEveryLevel(MultiresMesh& mesh, StrokeRecorder& recorder, UndoStack& stack, std::mt19937& rng) {
    for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
        REQUIRE(mesh.setActiveLevel(k));
        stack.push(randomStroke(mesh, recorder, rng));
    }
}

} // namespace

TEST_CASE("Adding a level undoes and redoes bit-exactly", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    UndoStack stack;
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(1);
    sculptEveryLevel(mesh, recorder, stack, rng);
    REQUIRE(mesh.setActiveLevel(0));
    const MultiresMesh before = mesh;

    auto command = std::make_unique<AddLevelCommand>(mesh);
    const AddLevelCommand* add = command.get();
    REQUIRE(stack.execute(std::move(command)));
    CHECK(add->result().status == AddLevelStatus::Added);
    CHECK(mesh.levelCount() == 3);
    CHECK(mesh.activeLevel() == 2);
    const MultiresMesh after = mesh;
    const std::size_t doneBytes = stack.totalBytes();
    const std::size_t levelBytes =
        MultiresUndoAccess::levelBytes(mesh.levelData(2)); // moved, not copied, by undo
    CHECK(add->byteSize() == sizeof(AddLevelCommand));

    REQUIRE(stack.undo());
    requireSameRaw(mesh, before); // back on level 0, as before the command
    CHECK(add->byteSize() == sizeof(AddLevelCommand) + levelBytes);
    CHECK(stack.totalBytes() == doneBytes + levelBytes);

    REQUIRE(stack.redo());
    requireSameRaw(mesh, after);
    CHECK(stack.totalBytes() == doneBytes);
}

TEST_CASE("Adding a level built on a worker goes through the same command", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    MultiresMesh reference = mesh;
    REQUIRE(reference.addLevel().status == AddLevelStatus::Added);
    const MultiresMesh before = mesh;

    LevelBuild built = mesh.buildNextLevel();
    REQUIRE(built.level.has_value());
    UndoStack stack;
    REQUIRE(stack.execute(std::make_unique<AddLevelCommand>(mesh, std::move(*built.level))));
    requireSameRaw(mesh, reference);
    REQUIRE(stack.undo());
    requireSameRaw(mesh, before);
    REQUIRE(stack.redo());
    requireSameRaw(mesh, reference);
}

TEST_CASE("The memory guard counts the level a deleted level's history entry holds", "[undo][multires]") {
    // M2 review F5: after Delete Highest Level the history holds that level (3.2 GB at
    // level 6); adding a level must count it (LevelController passes the history's
    // bytes). Mutant: fitsBudget ignores what is held elsewhere.
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    REQUIRE(stack.execute(std::make_unique<DeleteHighestLevelCommand>(mesh)));
    const uint64_t history = stack.totalBytes();
    REQUIRE(history > MultiresUndoAccess::levelBytes(mesh.levelData(1))); // it holds level 2
    const MemoryEstimate next = mesh.estimateNextLevel();
    const uint64_t peak =
        mesh.allocatedBytes() + mesh.indexBytes() + next.cpuBytes + next.bvhBytes + next.transientBytes;

    CHECK(mesh.fitsBudget(MemoryBudget{peak, 0}));                         // the levels alone fit
    CHECK_FALSE(mesh.fitsBudget(MemoryBudget{peak, 0}, nullptr, history)); // not with the history
    CHECK_FALSE(mesh.fitsBudget(MemoryBudget{peak + history - 1, 0}, nullptr, history));
    CHECK(mesh.fitsBudget(MemoryBudget{peak + history, 0}, nullptr, history));
}

TEST_CASE("Adding a level over budget is refused and not recorded", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    UndoStack stack;
    MemoryBudget tiny;
    tiny.cpuBytes = 1;
    auto command = std::make_unique<AddLevelCommand>(mesh, tiny);
    CHECK_FALSE(stack.execute(std::move(command)));
    CHECK(stack.count() == 0);
    CHECK(mesh.levelCount() == 2);
}

TEST_CASE("Deleting the highest level undoes and redoes bit-exactly", "[undo]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(2);
    sculptEveryLevel(mesh, recorder, stack, rng); // ends on level 2, the highest
    const MultiresMesh before = mesh;
    const std::size_t levelBytes = MultiresUndoAccess::levelBytes(mesh.levelData(2));

    REQUIRE(stack.execute(std::make_unique<DeleteHighestLevelCommand>(mesh)));
    CHECK(mesh.levelCount() == 2);
    CHECK(mesh.activeLevel() == 1);
    const MultiresMesh after = mesh;
    CHECK(stack.command(stack.count() - 1).byteSize() == sizeof(DeleteHighestLevelCommand) + levelBytes);

    REQUIRE(stack.undo());
    requireSameRaw(mesh, before);
    CHECK(stack.command(stack.count() - 1).byteSize() == sizeof(DeleteHighestLevelCommand));
    REQUIRE(stack.redo());
    requireSameRaw(mesh, after);

    MultiresMesh base = makeMesh(0);
    CHECK_FALSE(stack.execute(std::make_unique<DeleteHighestLevelCommand>(base)));
}

TEST_CASE("Deleting the lower levels undoes and redoes bit-exactly", "[undo]") {
    MultiresMesh mesh = makeMesh(3);
    UndoStack stack;
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(4);
    sculptEveryLevel(mesh, recorder, stack, rng);
    REQUIRE(mesh.setActiveLevel(2));
    const MultiresMesh before = mesh;
    const MultiresLevel& level2 = mesh.levelData(2);
    const std::size_t held = sizeof(DeleteLowerLevelsCommand) + 2 * sizeof(MultiresLevel) +
                             MultiresUndoAccess::levelBytes(mesh.levelData(0)) +
                             MultiresUndoAccess::levelBytes(mesh.levelData(1)) +
                             (level2.smoothed.capacity() + level2.detail.capacity()) * sizeof(Vec3) +
                             level2.frames.capacity() * sizeof(TangentFrame);

    REQUIRE(stack.execute(std::make_unique<DeleteLowerLevelsCommand>(mesh)));
    CHECK(mesh.levelCount() == 2);
    CHECK(mesh.activeLevel() == 0);
    CHECK(mesh.levelData(0).detail.empty());
    CHECK(mesh.level(0).positions.size() == before.level(2).positions.size());
    CHECK(stack.command(stack.count() - 1).byteSize() == held);
    const MultiresMesh after = mesh;

    REQUIRE(stack.undo());
    requireSameRaw(mesh, before);
    CHECK(stack.command(stack.count() - 1).byteSize() == sizeof(DeleteLowerLevelsCommand));
    REQUIRE(stack.redo());
    requireSameRaw(mesh, after);

    // Sculpt the new base, then undo that and the deletion. Undoing the stroke leaves
    // the levels above the base marked stale, so compare them as seen.
    stack.push(randomStroke(mesh, recorder, rng));
    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    requireSameMesh(mesh, before);
    CHECK(mesh.activeLevel() == 2);
    REQUIRE(stack.redo());
    requireSameMesh(mesh, after);

    CHECK_FALSE(stack.execute(std::make_unique<DeleteLowerLevelsCommand>(mesh))); // the base is active
}

// A level added, then re-smoothed from a lower edit that is undone afterwards, holds
// arrays that no longer match the level below; putting it back must not call it current.
TEST_CASE("A level put back after being re-smoothed from an undone edit is re-smoothed again", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    UndoStack stack;
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(5);
    REQUIRE(stack.execute(std::make_unique<AddLevelCommand>(mesh)));
    const MultiresMesh added = mesh;
    REQUIRE(mesh.setActiveLevel(1));
    stack.push(randomStroke(mesh, recorder, rng)); // level 2 goes stale
    REQUIRE(mesh.setActiveLevel(2));               // and is re-smoothed from the edit
    REQUIRE(stack.undo());                         // the edit is gone, level 2 is stale again
    REQUIRE(stack.undo());                         // the level is taken while stale
    REQUIRE(stack.redo());
    requireSameMesh(mesh, added);
    CHECK(mesh.activeLevel() == 2);
}

TEST_CASE("Undoing a level command reports a topology change", "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    UndoStack stack;
    std::vector<MeshChange> changes;
    stack.setListener([&changes](UndoEvent event, const Command* command) {
        if (event == UndoEvent::Undone) {
            command->collectChanges(changes);
        }
    });
    REQUIRE(stack.execute(std::make_unique<DeleteHighestLevelCommand>(mesh)));
    REQUIRE(stack.undo());
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].topology);
    CHECK(changes[0].mesh == &mesh);
}

// A level taken while stale misses what its lower level recorded afterwards (deleting it
// made every remaining level current, so the mesh forgot the edits): put back, it must
// re-smooth in full, not as if nothing below it had moved.
TEST_CASE("A level deleted while stale is re-smoothed in full when put back", "[undo]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(8);
    REQUIRE(mesh.setActiveLevel(1));
    stack.push(randomStroke(mesh, recorder, rng)); // level 2 goes stale
    const MultiresMesh sculpted = mesh;
    REQUIRE(stack.execute(std::make_unique<DeleteHighestLevelCommand>(mesh)));
    REQUIRE(stack.undo());
    CHECK_FALSE(mesh.isCurrent(2));
    requireSameMesh(mesh, sculpted);
}

// Undoing "delete lower levels" gives back the old base, and with it the BVH order the
// shown level's GPU buffers are in: the shown level's BVH is the one it had before.
TEST_CASE("Undoing Delete Lower Levels restores the shown level's BVH order", "[undo]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    REQUIRE(mesh.setActiveLevel(1));
    const MultiresMesh before = mesh;
    REQUIRE(stack.execute(std::make_unique<DeleteLowerLevelsCommand>(mesh)));
    REQUIRE(mesh.prepareLevel(0)); // what the app does before showing the new base
    REQUIRE(stack.undo());
    REQUIRE(mesh.activeLevel() == 1);
    const LevelBvh* restored = mesh.levelBvh(1);
    const LevelBvh* original = before.levelBvh(1);
    REQUIRE(restored != nullptr);
    REQUIRE(original != nullptr);
    CHECK(std::vector<uint32_t>(restored->slotVertex().begin(), restored->slotVertex().end()) ==
          std::vector<uint32_t>(original->slotVertex().begin(), original->slotVertex().end()));
    CHECK(restored->leaves().size() == original->leaves().size());
    const Ray ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}};
    const std::optional<RayHit> a = mesh.raycast(ray);
    const std::optional<RayHit> b = before.raycast(ray);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    CHECK(a->face == b->face);
}
