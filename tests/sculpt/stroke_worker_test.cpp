// The StrokeWorker thread (sculpt/stroke_worker.h; ARCHITECTURE §3, §7): it gives the
// same edits as the engine run directly, hands every dirtied leaf to the patch sink, and
// its strokes undo bit-exactly (PRD M2 "Undo of 200 strokes restores mesh bit-exactly",
// here end to end through the worker, with random brushes on random levels).

#include "sculpt/stroke_worker.h"

#include "core/bvh/vertex_patch.h"
#include "core/undo/undo_stack.h"
#include "core/undo/undo_test_support.h"
#include "sculpt_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <vector>

using namespace cre;
using namespace cre::sculpt;
using namespace cre::sculpt::test;

namespace {

StrokeSettings settingsFor(BrushKind kind) {
    StrokeSettings settings;
    settings.brush = kind;
    settings.preset = defaultBrushPreset(kind);
    return settings;
}

// Feeds a stroke to the worker as the UI thread does, one sample at a time.
void feed(StrokeWorker& worker, MultiresMesh& mesh, const StrokeSettings& settings,
          const std::vector<input::PointerSample>& samples, std::timed_mutex* lock = nullptr) {
    worker.beginStroke(mesh, 0, settings, sphereCamera(), lock);
    for (const input::PointerSample& sample : samples) {
        worker.addSample(StrokeSample{sample, kViewport, steadyNowNs()});
    }
    worker.endStroke(settings.preset.name);
}

} // namespace

TEST_CASE("The worker edits the mesh exactly as the engine does and patches every dirty leaf",
          "[sculpt][worker]") {
    MultiresMesh direct = goldenSphere(2);
    MultiresMesh viaWorker = direct;
    const auto samples = curvedStroke(Vec2{360.0f, 280.0f}, Vec2{400.0f, 250.0f}, Vec2{440.0f, 300.0f}, 40);

    StrokeEngine engine(direct, settingsFor(BrushKind::Sculpt), sphereCamera());
    REQUIRE(engine.begin());
    for (const auto& sample : samples) {
        engine.add(sample, kViewport);
    }
    const std::unique_ptr<StrokeDelta> expected = engine.finish("Sculpt");
    REQUIRE(expected != nullptr);
    const std::vector<uint32_t> dirty = direct.levelBvh(2)->takeDirtyLeaves();

    std::mutex patchesMutex;
    std::set<uint32_t> patchedLeaves;
    int patches = 0;
    uint64_t earliestSource = 0;
    StrokeOutcome result;
    std::timed_mutex meshLock;
    {
        StrokeWorker worker(
            [&](std::size_t object, std::shared_ptr<const VertexPatch> patch, uint64_t sourceNs) {
                const std::lock_guard lock(patchesMutex);
                CHECK(object == 0);
                CHECK(sourceNs != 0);
                earliestSource = earliestSource == 0 ? sourceNs : std::min(earliestSource, sourceNs);
                ++patches;
                for (const VertexPatch::Range& range : patch->ranges) {
                    patchedLeaves.insert(range.leaf);
                }
            },
            [&](StrokeOutcome& outcome) { result = std::move(outcome); });
        feed(worker, viaWorker, settingsFor(BrushKind::Sculpt), samples, &meshLock);
        worker.waitUntilIdle();
        CHECK_FALSE(worker.strokeInProgress());
    }
    REQUIRE(result.delta != nullptr);
    CHECK(result.started);
    CHECK(result.stats.hits > 0);
    CHECK(undo_test::sameBits(viaWorker.active().positions, direct.active().positions));
    CHECK(std::equal(result.delta->vertices().begin(), result.delta->vertices().end(),
                     expected->vertices().begin(), expected->vertices().end()));
    CHECK(patches >= 1);
    for (const uint32_t leaf : dirty) {
        INFO("leaf " << leaf);
        CHECK(patchedLeaves.count(leaf) == 1); // a patch also carries the neighbours
    }
    CHECK(viaWorker.levelBvh(2)->takeDirtyLeaves().empty()); // the worker took them all
    CHECK(meshLock.try_lock());                              // released after the stroke
    meshLock.unlock();
}

TEST_CASE("A stroke left open when the worker stops is ended and reported", "[sculpt][worker]") {
    MultiresMesh mesh = goldenSphere(1);
    StrokeOutcome result;
    {
        StrokeWorker worker(nullptr, [&](StrokeOutcome& outcome) { result = std::move(outcome); });
        worker.beginStroke(mesh, 0, settingsFor(BrushKind::Sculpt), sphereCamera(), nullptr);
        for (const auto& sample :
             curvedStroke(Vec2{380.0f, 280.0f}, Vec2{400.0f, 300.0f}, Vec2{420.0f, 290.0f}, 10)) {
            worker.addSample(StrokeSample{sample, kViewport, 0});
        }
    } // destroyed without endStroke
    CHECK(result.started);
    CHECK(result.delta != nullptr);
}

// PRD M2 "Undo of 200 strokes restores mesh bit-exactly", end to end: 200 strokes of
// random brushes along random paths through the stroke worker, on random levels (the
// level steps between them are not undoable), each pushed on the UndoStack as the app
// does; then all undone, and all redone.
TEST_CASE("200 random strokes through the worker undo and redo bit-exactly", "[sculpt][worker][undo]") {
    MultiresMesh mesh(makeQuadSphere(8));
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    const MultiresMesh start = mesh;
    UndoStack stack;
    std::mt19937 rng(20260930);

    std::vector<std::unique_ptr<StrokeDelta>> finished;
    std::mutex finishedMutex;
    StrokeWorker worker(nullptr, [&](StrokeOutcome& outcome) {
        const std::lock_guard lock(finishedMutex);
        finished.push_back(std::move(outcome.delta));
    });

    std::size_t firstLevel = 0;
    int strokes = 0;
    int brushes[kBrushKindCount] = {};
    while (strokes < 200) {
        const std::size_t level = rng() % mesh.levelCount();
        REQUIRE(mesh.setActiveLevel(level)); // the UI thread, between strokes
        const auto kind = static_cast<BrushKind>(rng() % kBrushKindCount);
        feed(worker, mesh, settingsFor(kind), randomStroke(rng, 12));
        worker.waitUntilIdle();
        std::unique_ptr<StrokeDelta> delta;
        {
            const std::lock_guard lock(finishedMutex);
            REQUIRE(finished.size() == 1);
            delta = std::move(finished.front());
            finished.clear();
        }
        if (delta == nullptr) {
            continue; // the random path missed the sphere
        }
        if (stack.count() == 0) {
            firstLevel = level;
        }
        stack.push(std::move(delta));
        ++strokes;
        ++brushes[static_cast<std::size_t>(kind)];
    }
    for (const int count : brushes) {
        CHECK(count > 3); // every brush is exercised (200 strokes over 17 brushes: about 12 each)
    }
    const MultiresMesh end = mesh;

    while (stack.undo()) {
    }
    CHECK(stack.index() == 0);
    undo_test::requireSameMesh(mesh, start);
    CHECK(mesh.activeLevel() == firstLevel);

    while (stack.redo()) {
    }
    undo_test::requireSameMesh(mesh, end);
}
