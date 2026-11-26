// Freeze undo records and propagation (core/undo/freeze_commands.h,
// core/multires/subdivision.h; MUDBOX_PARITY §7 "Freeze"; ADR-010 pattern, ADR-014).

#include "core/mesh/freeze_mask.h"
#include "core/undo/freeze_commands.h"
#include "core/undo/level_commands.h"
#include "core/undo/undo_stack.h"
#include "undo_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <random>
#include <vector>

using namespace cumadh;
using namespace cumadh::undo_test;

namespace {

// A random partial mask on level `level`: a third free, a third frozen, a third between.
void randomMask(MultiresMesh& mesh, std::size_t level, std::mt19937& rng) {
    const auto count = static_cast<uint32_t>(mesh.level(level).positions.size());
    std::vector<uint32_t> vertices(count);
    std::vector<float> values(count);
    std::uniform_real_distribution<float> between(0.01f, 0.99f);
    for (uint32_t v = 0; v < count; ++v) {
        vertices[v] = v;
        const uint32_t kind = rng() % 3;
        values[v] = kind == 0 ? 0.0f : kind == 1 ? 1.0f : between(rng);
    }
    REQUIRE(mesh.setFreeze(level, vertices, values));
}

std::vector<float> maskOf(const Mesh& mesh) {
    std::vector<float> values(mesh.positions.size());
    for (uint32_t v = 0; v < values.size(); ++v) {
        values[v] = freezeAt(mesh, v);
    }
    return values;
}

} // namespace

TEST_CASE("Invert clear curvature and border freeze commands undo and redo bit-exactly",
          "[core][undo][freeze]") {
    std::mt19937 rng(20261001);
    MultiresMesh mesh = makeMesh(2);
    randomMask(mesh, 1, rng);
    randomMask(mesh, 2, rng);
    const MultiresMesh start = mesh;
    UndoStack stack;
    REQUIRE(stack.execute(std::make_unique<FreezeLevelCommand>(mesh, 2, FreezeOperation::Invert)));
    CHECK(maskOf(mesh.level(2)) == invertedFreeze(start.level(2)));
    const MultiresMesh inverted = mesh;
    REQUIRE(stack.execute(std::make_unique<FreezeLevelCommand>(mesh, 1, FreezeOperation::Curvature, 0.5f)));
    CHECK(mesh.activeLevel() == 1); // a freeze change shows its level
    CHECK(maskOf(mesh.level(1)) == curvatureFreeze(start.level(1), 0.5f));
    REQUIRE(stack.execute(std::make_unique<FreezeLevelCommand>(mesh, 1, FreezeOperation::Clear)));
    CHECK(maskOf(mesh.level(1)) == std::vector<float>(mesh.level(1).positions.size(), 0.0f));
    const MultiresMesh end = mesh;

    // A closed sphere has no border, and clearing a clear mask changes nothing: the
    // stack drops both.
    CHECK_FALSE(stack.execute(std::make_unique<FreezeLevelCommand>(mesh, 1, FreezeOperation::Border)));
    CHECK_FALSE(stack.execute(std::make_unique<FreezeLevelCommand>(mesh, 1, FreezeOperation::Clear)));
    CHECK(stack.count() == 3);

    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    requireSameMesh(mesh, inverted); // not raw: undoing the level-1 commands showed level 1
    REQUIRE(stack.undo());
    requireSameMesh(mesh, start);
    for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
        CHECK(sameBits(maskOf(mesh.level(k)), maskOf(start.level(k))));
    }
    while (stack.redo()) {
    }
    requireSameMesh(mesh, end);
}

TEST_CASE("A freeze command keeps only the vertices it changed", "[core][undo][freeze]") {
    MultiresMesh mesh = makeMesh(1);
    REQUIRE(mesh.setFreeze(1, std::vector<uint32_t>{3, 5}, std::vector<float>{1.0f, 0.5f}));
    FreezeLevelCommand clear(mesh, 1, FreezeOperation::Clear);
    REQUIRE(clear.redo());
    CHECK(clear.changedCount() == 2);
    std::vector<MeshChange> changes;
    clear.collectChanges(changes);
    REQUIRE(changes.size() == 1);
    CHECK(changes.front().level == 1);
    CHECK(std::vector<uint32_t>(changes.front().vertices.begin(), changes.front().vertices.end()) ==
          std::vector<uint32_t>{3, 5});
    clear.undo();
    CHECK(freezeAt(mesh.level(1), 3) == 1.0f);
    CHECK(freezeAt(mesh.level(1), 5) == 0.5f);
}

TEST_CASE("Freeze deltas merge with the oldest before and the newest after", "[core][undo][freeze]") {
    MultiresMesh mesh = makeMesh(1);
    const MultiresMesh start = mesh;
    FreezeRecorder recorder(mesh);
    REQUIRE(recorder.beginStroke(1));
    recorder.recordBefore(std::vector<uint32_t>{2, 4});
    REQUIRE(mesh.setFreeze(1, std::vector<uint32_t>{2, 4}, std::vector<float>{0.5f, 0.25f}));
    recorder.recordBefore(std::vector<uint32_t>{2}); // seen: its first value is kept
    REQUIRE(mesh.setFreeze(1, std::vector<uint32_t>{2}, std::vector<float>{0.75f}));
    std::unique_ptr<FreezeDelta> first = recorder.endStroke("freeze");
    REQUIRE(first != nullptr);
    CHECK(std::vector<float>(first->before().begin(), first->before().end()) ==
          std::vector<float>{0.0f, 0.0f});
    CHECK(std::vector<float>(first->after().begin(), first->after().end()) ==
          std::vector<float>{0.75f, 0.25f});

    REQUIRE(recorder.beginStroke(1));
    recorder.recordBefore(std::vector<uint32_t>{4, 6});
    REQUIRE(mesh.setFreeze(1, std::vector<uint32_t>{4, 6}, std::vector<float>{1.0f, 1.0f}));
    std::unique_ptr<FreezeDelta> second = recorder.endStroke("freeze");
    REQUIRE(second != nullptr);
    const MultiresMesh end = mesh;

    std::unique_ptr<Command> merged = first->coalescedWith(*second);
    REQUIRE(merged != nullptr);
    const auto& delta = dynamic_cast<const FreezeDelta&>(*merged);
    CHECK(std::vector<uint32_t>(delta.vertices().begin(), delta.vertices().end()) ==
          std::vector<uint32_t>{2, 4, 6});
    CHECK(std::vector<float>(delta.before().begin(), delta.before().end()) ==
          std::vector<float>{0.0f, 0.0f, 0.0f});
    CHECK(std::vector<float>(delta.after().begin(), delta.after().end()) ==
          std::vector<float>{0.75f, 1.0f, 1.0f});
    merged->undo();
    requireSameRaw(mesh, start);
    merged->redo();
    requireSameRaw(mesh, end);

    // A stroke that changes no value records nothing.
    REQUIRE(recorder.beginStroke(1));
    recorder.recordBefore(std::vector<uint32_t>{4});
    REQUIRE(mesh.setFreeze(1, std::vector<uint32_t>{4}, std::vector<float>{1.0f}));
    CHECK(recorder.endStroke("freeze") == nullptr);
}

// ADR-014 propagation: a new level's mask is the level below's carried up linearly; a
// child of fully frozen parents is exactly 1, of free ones exactly 0.
TEST_CASE("Adding a level carries the freeze mask up and undoing it keeps the mask", "[core][undo][freeze]") {
    MultiresMesh mesh(makeQuadSphere(4));
    const Mesh& base = mesh.base();
    std::vector<uint32_t> vertices;
    std::vector<float> values;
    for (uint32_t v = 0; v < base.positions.size(); ++v) {
        const float x = base.positions[v].x;
        if (x > 0.2f) {
            vertices.push_back(v);
            values.push_back(x > 0.6f ? 1.0f : 0.5f);
        }
    }
    REQUIRE(mesh.setFreeze(0, vertices, values));
    UndoStack stack;
    REQUIRE(stack.execute(std::make_unique<AddLevelCommand>(mesh)));
    REQUIRE(stack.execute(std::make_unique<AddLevelCommand>(mesh)));
    for (std::size_t k = 1; k <= 2; ++k) {
        INFO("level " << k);
        const Mesh& below = mesh.level(k - 1);
        const Mesh& level = mesh.level(k);
        REQUIRE(level.freeze.size() == level.positions.size());
        // OpenSubdiv numbers the children of the level's vertices first, in order.
        for (uint32_t v = 0; v < below.positions.size(); ++v) {
            CHECK(level.freeze[v] == freezeAt(below, v));
        }
        for (uint32_t f = 0; f < below.faceCount(); ++f) {
            const auto corners = below.faceVertices(f);
            const bool allFrozen = std::all_of(corners.begin(), corners.end(),
                                               [&below](uint32_t v) { return freezeAt(below, v) == 1.0f; });
            const bool allFree = std::all_of(corners.begin(), corners.end(),
                                             [&below](uint32_t v) { return freezeAt(below, v) == 0.0f; });
            // The face's child vertices are those of its child quads (four corners each).
            for (uint32_t c = 0; c < corners.size(); ++c) {
                for (const uint32_t child : level.faceVertices(below.faces[f].firstCorner + c)) {
                    if (allFrozen) {
                        CHECK(level.freeze[child] == 1.0f);
                    }
                    if (allFree) {
                        CHECK(level.freeze[child] == 0.0f);
                    }
                }
            }
        }
        for (const float value : level.freeze) {
            CHECK(value >= 0.0f);
            CHECK(value <= 1.0f);
        }
    }
    const MultiresMesh two = mesh;
    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    REQUIRE(stack.redo());
    REQUIRE(stack.redo());
    requireSameRaw(mesh, two);
    REQUIRE(stack.execute(std::make_unique<DeleteHighestLevelCommand>(mesh)));
    REQUIRE(stack.undo());
    requireSameMesh(mesh, two);
}
