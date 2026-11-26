// The StrokeWorker thread (sculpt/stroke_worker.h; ARCHITECTURE §3, §7; ADR-011): it
// gives the same edits as the engine run directly, hands every dirtied leaf to the patch
// sink, writes only under the mesh lock, keeps the mesh and the lock alive for as long
// as it uses them, reports a stroke as in progress until its finished callback has
// returned, and its strokes undo bit-exactly (PRD M2 "Undo of 200 strokes restores mesh
// bit-exactly", here end to end through the worker, with random brushes on random
// levels).

#include "sculpt/stroke_worker.h"

#include "core/bvh/vertex_patch.h"
#include "core/undo/undo_stack.h"
#include "core/undo/undo_test_support.h"
#include "sculpt_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;

namespace {

StrokeSettings settingsFor(BrushKind kind) {
    StrokeSettings settings;
    settings.brush = kind;
    settings.preset = defaultBrushPreset(kind);
    return settings;
}

// Feeds a stroke to the worker as the UI thread does, one sample at a time.
void feed(StrokeWorker& worker, std::shared_ptr<MultiresMesh> mesh, const StrokeSettings& settings,
          const std::vector<input::PointerSample>& samples,
          std::shared_ptr<std::timed_mutex> lock = nullptr) {
    worker.beginStroke(std::move(mesh), 0, settings, sphereCamera(), std::move(lock));
    for (const input::PointerSample& sample : samples) {
        worker.addSample(StrokeSample{sample, kViewport, steadyNowNs()});
    }
    worker.endStroke(settings.preset.name);
}

} // namespace

TEST_CASE("The worker edits the mesh exactly as the engine does and patches every dirty leaf",
          "[sculpt][worker]") {
    MultiresMesh direct = goldenSphere(2);
    auto viaWorker = std::make_shared<MultiresMesh>(direct);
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
    auto meshLock = std::make_shared<std::timed_mutex>();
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
        feed(worker, viaWorker, settingsFor(BrushKind::Sculpt), samples, meshLock);
        worker.waitUntilIdle();
        CHECK_FALSE(worker.strokeInProgress());
    }
    REQUIRE(result.delta != nullptr);
    CHECK(result.started);
    CHECK(result.stats.hits > 0);
    CHECK(result.mesh == viaWorker); // the outcome names the mesh its delta points into
    CHECK(undo_test::sameBits(viaWorker->active().positions, direct.active().positions));
    const auto* delta = dynamic_cast<const StrokeDelta*>(result.delta.get());
    REQUIRE(delta != nullptr);
    CHECK(std::equal(delta->vertices().begin(), delta->vertices().end(), expected->vertices().begin(),
                     expected->vertices().end()));
    CHECK(patches >= 1);
    for (const uint32_t leaf : dirty) {
        INFO("leaf " << leaf);
        CHECK(patchedLeaves.count(leaf) == 1); // a patch also carries the neighbours
    }
    CHECK(viaWorker->levelBvh(2)->takeDirtyLeaves().empty()); // the worker took them all
    CHECK(meshLock->try_lock());                              // released after the stroke
    meshLock->unlock();
}

TEST_CASE("A stroke left open when the worker stops is ended and reported", "[sculpt][worker]") {
    auto mesh = std::make_shared<MultiresMesh>(goldenSphere(1));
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
    auto shared = std::make_shared<MultiresMesh>(makeQuadSphere(8));
    MultiresMesh& mesh = *shared;
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    const MultiresMesh start = mesh;
    UndoStack stack;
    std::mt19937 rng(20260930);

    std::vector<std::unique_ptr<Command>> finished; // StrokeDelta, or FreezeDelta for Freeze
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
        feed(worker, shared, settingsFor(kind), randomStroke(rng, 12));
        worker.waitUntilIdle();
        std::unique_ptr<Command> delta;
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
        // Every brush is exercised (200 strokes over 18 brushes: about 11 each). Freeze
        // strokes freeze vertices that later strokes then leave alone (ADR-014), and the
        // masks are compared too (requireSameMesh).
        CHECK(count > 3);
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

// ---- The one-writer rule and ownership (ADR-011). Each test was shown to fail on the
// mutant its comment names. ----

namespace {

// Two positions arrays with the same bits.
bool unchanged(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0;
}

const auto kBlocked = std::chrono::milliseconds(300);

std::vector<input::PointerSample> shortStroke() {
    return curvedStroke(Vec2{360.0f, 280.0f}, Vec2{400.0f, 250.0f}, Vec2{440.0f, 300.0f}, 30);
}

} // namespace

TEST_CASE("The worker writes the mesh only while it holds the mesh lock", "[sculpt][worker][concurrency]") {
    // Mutant: the worker never takes the lock. It then sculpts while this thread holds it.
    auto mesh = std::make_shared<MultiresMesh>(goldenSphere(2));
    const std::vector<Vec3> before = mesh->active().positions;
    auto lock = std::make_shared<std::timed_mutex>();
    StrokeWorker worker(nullptr, nullptr);

    lock->lock(); // a UI-thread reader, or an undo job, holds it
    feed(worker, mesh, settingsFor(BrushKind::Sculpt), shortStroke(), lock);
    std::this_thread::sleep_for(kBlocked);
    CHECK(worker.strokeInProgress());
    CHECK(unchanged(mesh->active().positions, before)); // safe to read: the worker must be waiting
    lock->unlock();

    worker.waitUntilIdle();
    CHECK_FALSE(unchanged(mesh->active().positions, before));
}

TEST_CASE("The worker keeps the mesh and its lock alive while it uses them",
          "[sculpt][worker][concurrency]") {
    // B1 of the M2 review: the owner (the viewport) was destroyed before the worker was
    // joined, freeing the scene and the lock under it. Mutant: the worker holds a
    // non-owning pointer (as the old raw MultiresMesh*), so the mesh dies with the
    // owner's reference.
    auto mesh = std::make_shared<MultiresMesh>(goldenSphere(2));
    auto lock = std::make_shared<std::timed_mutex>();
    const std::weak_ptr<MultiresMesh> meshAlive = mesh;
    const std::weak_ptr<std::timed_mutex> lockAlive = lock;
    std::timed_mutex* heldLock = lock.get();

    std::mutex resultMutex;
    StrokeOutcome result;
    StrokeWorker worker(nullptr, [&](StrokeOutcome& outcome) {
        const std::lock_guard guard(resultMutex);
        result = std::move(outcome);
    });
    heldLock->lock(); // the worker falls behind
    feed(worker, mesh, settingsFor(BrushKind::Sculpt), shortStroke(), lock);
    mesh.reset(); // the owner goes: only its own references may go with it
    lock.reset();
    CHECK_FALSE(meshAlive.expired());
    CHECK_FALSE(lockAlive.expired());
    heldLock->unlock(); // still alive: the worker owns it too
    worker.waitUntilIdle();

    CHECK(lockAlive.expired()); // released once the stroke was handed over
    {
        const std::lock_guard guard(resultMutex);
        REQUIRE(result.delta != nullptr);
        CHECK_FALSE(meshAlive.expired()); // the outcome's delta points into it
        result = StrokeOutcome{};
    }
    CHECK(meshAlive.expired());
}

TEST_CASE("A stroke is in progress until its finished callback has returned",
          "[sculpt][worker][concurrency]") {
    // The owner records the stroke's undo entry from the callback (a queued call in the
    // app); until then level commands, undo and Import stay refused. Mutant: the worker
    // counts the stroke as finished before it calls back.
    auto mesh = std::make_shared<MultiresMesh>(goldenSphere(1));
    std::atomic<bool> busyInCallback{false};
    std::atomic<bool> callbackReturned{false};
    std::atomic<StrokeWorker*> self{nullptr};
    StrokeWorker worker(nullptr, [&](StrokeOutcome&) {
        busyInCallback = self.load()->strokeInProgress();
        std::this_thread::sleep_for(kBlocked); // the owner takes its time
        callbackReturned = true;
    });
    self = &worker;
    feed(worker, mesh, settingsFor(BrushKind::Sculpt),
         curvedStroke(Vec2{380.0f, 280.0f}, Vec2{400.0f, 300.0f}, Vec2{420.0f, 290.0f}, 10));
    worker.waitUntilIdle();
    CHECK(callbackReturned);
    CHECK(busyInCallback);
    CHECK_FALSE(worker.strokeInProgress());
}

TEST_CASE("Strokes that share a batch are timed without overlap", "[sculpt][worker][td009]") {
    // TD-009: a batch that held several strokes timed each from the batch's start, so
    // the worker's time per dab came out two to five times what it did. The strokes'
    // timed shares (dabs, patches) cannot add up to more than the time the worker ran.
    // Mutant: each stroke is timed from the batch's start again.
    auto mesh = std::make_shared<MultiresMesh>(goldenSphere(3));
    auto lock = std::make_shared<std::timed_mutex>();
    std::mutex resultMutex;
    std::vector<StrokeOutcome> outcomes;
    StrokeWorker worker([](std::size_t, std::shared_ptr<const VertexPatch>, uint64_t) {},
                        [&](StrokeOutcome& outcome) {
                            const std::lock_guard guard(resultMutex);
                            outcomes.push_back(std::move(outcome));
                        });
    lock->lock(); // the worker blocks in its first batch: the strokes after it share one
    for (int stroke = 0; stroke < 3; ++stroke) {
        feed(worker, mesh, settingsFor(BrushKind::Sculpt),
             curvedStroke(Vec2{340.0f, 280.0f}, Vec2{400.0f, 240.0f}, Vec2{460.0f, 300.0f}, 60), lock);
    }
    const auto released = std::chrono::steady_clock::now();
    lock->unlock();
    worker.waitUntilIdle();
    const double wallMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - released).count();

    const std::lock_guard guard(resultMutex);
    REQUIRE(outcomes.size() == 3);
    double timedMs = 0.0;
    for (const StrokeOutcome& outcome : outcomes) {
        CHECK(outcome.stats.hits > 0);
        CHECK(outcome.samplesMs <= outcome.dabMs);
        timedMs += outcome.dabMs + outcome.patchMs - outcome.lockWaitMs;
    }
    CHECK(timedMs <= wallMs);
}
