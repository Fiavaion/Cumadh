// PRD M2 "Undo of 200 strokes restores mesh bit-exactly" (ARCHITECTURE §2.5, ADR-010):
// random strokes on random levels with level operations in between, undone and redone
// as a whole, compared bit for bit with the states before and after.

#include "core/undo/level_commands.h"
#include "core/undo/stroke_delta.h"
#include "core/undo/undo_stack.h"
#include "undo_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <random>

using namespace cumadh;
using namespace cumadh::undo_test;

TEST_CASE(
    "Undoing 200 strokes on several levels restores the mesh bit-exactly, and redoing them the end state",
    "[undo]") {
    MultiresMesh mesh = makeMesh(1);
    UndoStack stack;
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(20260929);
    const MultiresMesh start = mesh;

    int strokes = 0;
    int levelCommands = 0;
    std::size_t firstLevel = 0; // the level the first command shows when undone
    while (strokes < 200) {
        const unsigned roll = rng() % 16;
        if (roll == 0 && mesh.levelCount() < 4) {
            if (stack.count() == 0) {
                firstLevel = mesh.activeLevel();
            }
            REQUIRE(stack.execute(std::make_unique<AddLevelCommand>(mesh)));
            ++levelCommands;
            continue;
        }
        if (roll == 1 && mesh.levelCount() > 2) {
            if (stack.count() == 0) {
                firstLevel = mesh.activeLevel();
            }
            REQUIRE(stack.execute(std::make_unique<DeleteHighestLevelCommand>(mesh)));
            ++levelCommands;
            continue;
        }
        // Step to a random level (not undoable), which re-smooths it if an edit below
        // made it stale, then sculpt there.
        const std::size_t level = rng() % mesh.levelCount();
        REQUIRE(mesh.setActiveLevel(level));
        if (stack.count() == 0) {
            firstLevel = level;
        }
        std::unique_ptr<StrokeDelta> stroke = randomStroke(mesh, recorder, rng);
        REQUIRE(stroke != nullptr);
        stack.push(std::move(stroke));
        ++strokes;
    }
    CHECK(levelCommands > 5); // the seed exercises level operations between strokes
    CHECK(stack.count() == static_cast<std::size_t>(strokes + levelCommands));
    const MultiresMesh end = mesh;

    while (stack.undo()) {
    }
    CHECK(stack.index() == 0);
    requireSameMesh(mesh, start);
    CHECK(mesh.activeLevel() == firstLevel);

    while (stack.redo()) {
    }
    CHECK(stack.index() == stack.count());
    requireSameMesh(mesh, end);
}

// The case that needs offsets rather than positions, spelled out: level 2 is sculpted,
// then level 1 under it, then level 2 is shown again, which re-smooths it from the new
// level 1 and re-applies its offsets. Undoing both strokes must give level 2 back the
// positions it had, bit for bit.
TEST_CASE("Undo is bit-exact across a lower-level edit and the re-smoothing it causes", "[undo]") {
    MultiresMesh mesh = makeMesh(2);
    UndoStack stack;
    StrokeRecorder recorder(mesh);
    std::mt19937 rng(7);
    const MultiresMesh start = mesh;

    stack.push(randomStroke(mesh, recorder, rng)); // level 2
    const MultiresMesh afterFirst = mesh;
    REQUIRE(mesh.setActiveLevel(1));
    stack.push(randomStroke(mesh, recorder, rng)); // level 1: level 2 is now stale
    REQUIRE(mesh.setActiveLevel(2));               // re-smooths level 2
    stack.push(randomStroke(mesh, recorder, rng)); // level 2 again
    const MultiresMesh end = mesh;

    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    requireSameMesh(mesh, afterFirst);
    CHECK(mesh.activeLevel() == 1); // undo shows the level it changed
    REQUIRE(stack.undo());
    requireSameMesh(mesh, start);
    CHECK(mesh.activeLevel() == 2);

    while (stack.redo()) {
    }
    requireSameMesh(mesh, end);
}
