#pragma once

// The StrokeWorker thread (ARCHITECTURE §3 and §7; CLAUDE.md "Brush strokes are sampled
// on a worker thread; the UI thread only records input events").
//
//   UI thread                         worker thread
//   beginStroke(mesh, settings, cam)  ─┐
//   addSample(sample) x n             ─┼─► StrokeQueue ─► StrokeEngine: sample ─► dabs
//   endStroke(label)                  ─┘                   ─► ray cast, gather, brush,
//                                                            record, setPositions
//                                      after each batch: dirty BVH leaves ─► VertexPatch
//                                                            ─► PatchSink (render thread)
//                                      at the end: StrokeFinished(delta) ─► UI's UndoStack
//
// A Freeze brush stroke runs through a FreezeStroke (freeze_stroke.h) instead of the
// StrokeEngine: it writes the freeze mask, and its patches carry the overlay.
//
// Any other kind of stroke (a paint stroke, app/paint_stroke_job.h) comes as a
// WorkerStroke: the worker runs its samples in the same batches, under the same mesh lock,
// and calls its flush() where it would build a sculpt patch. Jobs (run()) run in order with
// strokes, under the worker's ownership of the scene (they count as strokes for
// strokeInProgress()): what must change paint data on the one thread that paints it. A job
// queued while a stroke is open (a render thread that started again mid-stroke asks for
// the paint to be sent again) waits until that stroke has ended, so it never changes what
// an open stroke is using (M4 review F3); jobs keep their order among themselves.
//
// Failures: nothing a stroke or job throws leaves the thread (that would end the
// application, M4 review B1). A stroke whose begin, sample or end throws (running out of
// memory) stops taking samples, is ended as far as it can be, and its outcome carries the
// failure; a job that throws is reported through the same callback with an empty stroke.
//
// The UI thread only appends to the queue (a mutex and a condition variable; a copy per
// sample). The worker drains everything queued so far as one batch: it applies the
// batch's dabs, then turns the BVH leaves they dirtied into one patch (positions and
// recomputed normals of those leaves and their neighbours, core/bvh/vertex_patch.h) and
// hands it to the sink, which queues it for the render thread. A slow frame therefore
// makes the next patch cover more dabs, never makes the input wait.
//
// Ownership (ARCHITECTURE §7, one writer per mesh; ADR-011): from beginStroke until the
// StrokeFinished callback has returned, the worker is the mesh's only writer. The owner
// must not write the mesh (undo, level operations) until then, and reads it from other
// threads only under `meshLock`, which the worker holds while it applies a batch and
// builds its patch. The callbacks run on the worker thread.
//
// Lifetime: the worker shares ownership of the mesh and of its lock (shared_ptr; in
// the app the mesh pointer aliases the scene that holds it), from beginStroke until the
// stroke's outcome is handed over, and the outcome keeps the mesh alive after that. So
// the order in which the owner's objects are destroyed cannot free either under the
// worker: destroying the StrokeWorker finishes and joins, and whatever else goes
// first only drops its own reference.
//
// Latency (PRD §5): each sample carries the time the UI thread received it; a patch
// carries the earliest such time among the samples of its batch, so the sink can
// measure pen sample to upload.

#include "core/input/pointer_sample.h"
#include "core/math/run_catching.h"
#include "core/math/vec.h"
#include "core/math/worker_pool.h"
#include "core/scene/camera.h"
#include "core/undo/command.h"
#include "sculpt/freeze_stroke.h"
#include "sculpt/stroke_engine.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace cumadh {
class MultiresMesh;
struct VertexPatch;
} // namespace cumadh

namespace cumadh::sculpt {

// One recorded pointer sample on its way to the worker.
struct StrokeSample {
    input::PointerSample sample;
    Vec2 viewportPixels{1.0f, 1.0f}; // the viewport's size when it was recorded
    uint64_t receivedNs = 0;         // steady-clock time the UI thread received it (0: unknown)
};

// Nanoseconds on std::chrono::steady_clock, the clock StrokeSample::receivedNs uses.
uint64_t steadyNowNs();

// A stroke's outcome: its undo record (null if it changed nothing; a StrokeDelta, or a
// FreezeDelta for the Freeze brush) and statistics.
struct StrokeOutcome {
    std::size_t object = 0;
    // The mesh the stroke edited, kept alive for the delta, which points into it; the
    // owner compares it with what it shows now before recording the delta.
    std::shared_ptr<MultiresMesh> mesh;
    std::unique_ptr<Command> delta;
    StrokeStats stats;
    bool started = false; // false: the level was stale or had no BVH, nothing was written
    // Worker time (benchmark): batches, milliseconds applying dabs and building patches.
    uint32_t batches = 0;
    double dabMs = 0.0;
    double patchMs = 0.0;
    uint64_t patchedVertices = 0; // vertices carried by the stroke's patches (ADR-009, TD-006)
    // Parts of dabMs (TD-009): waiting for the mesh lock, the engine's sample handling (the
    // sampler and every dab it made final) and the end of the stroke (its last dabs and
    // the undo record).
    double lockWaitMs = 0.0;
    double samplesMs = 0.0;
    double finishMs = 0.0;
    // What a stroke's or job's code threw (core/math/run_catching.h); none normally. The delta
    // (if any) holds what was done before it.
    ThreadFailure failure;
    bool job = false; // the outcome of a job (run()) that threw, not of a stroke
};

using PatchSink =
    std::function<void(std::size_t object, std::shared_ptr<const VertexPatch> patch, uint64_t sourceNs)>;

// A stroke the worker runs through this interface instead of the sculpt engine (a paint
// stroke). Every call is on the worker thread, with the mesh lock held.
class WorkerStroke {
  public:
    virtual ~WorkerStroke() = default;
    // Starts the stroke, with the worker's pool for its per-dab work. False: refused,
    // nothing will be done (the outcome reports started = false).
    virtual bool begin(WorkerPool& pool) = 0;
    virtual void add(const input::PointerSample& sample, Vec2 viewportPixels) = 0;
    // The last dabs, and the undo record (null if nothing changed).
    virtual std::unique_ptr<Command> finish(std::string label) = 0;
    // After each batch and after finish(): hands what the batch changed to the renderer.
    // `sourceNs`: the earliest pen sample behind it (0 if unknown).
    virtual void flush(uint64_t sourceNs) = 0;
    // Dabs and hits so far (StrokeStats::dabs, hits; the rest as the stroke fills it).
    virtual StrokeStats stats() const = 0;
};
using StrokeFinished = std::function<void(StrokeOutcome& outcome)>;

class StrokeWorker {
  public:
    // Starts the thread. `sink` may be null (headless: patches are not built, the dirty
    // flags are cleared); `finished` may be null.
    StrokeWorker(PatchSink sink, StrokeFinished finished);
    // Finishes the queued work (a stroke left open is ended), then joins.
    ~StrokeWorker();

    StrokeWorker(const StrokeWorker&) = delete;
    StrokeWorker& operator=(const StrokeWorker&) = delete;

    // ---- UI thread ----
    // Starts a stroke on `mesh` (scene object `object`), on its active level, seen
    // through `camera`. `meshLock` (may be null) is held while the worker writes. The
    // worker keeps both alive until the stroke is finished (see above). Strokes queue
    // behind each other.
    void beginStroke(std::shared_ptr<MultiresMesh> mesh, std::size_t object, const StrokeSettings& settings,
                     const Camera& camera, std::shared_ptr<std::timed_mutex> meshLock);
    // Starts a WorkerStroke (see above) on `mesh`, scene object `object`; the samples and
    // the end come through addSample and endStroke as for any stroke.
    void beginStroke(std::unique_ptr<WorkerStroke> stroke, std::shared_ptr<MultiresMesh> mesh,
                     std::size_t object, std::shared_ptr<std::timed_mutex> meshLock);
    // Runs `job` on the worker thread after everything queued so far, holding `meshLock`
    // (may be null) and sharing ownership of `keepAlive` (the scene it works on) until it
    // has run. strokeInProgress() is true from here until it has.
    void run(std::function<void()> job, std::shared_ptr<std::timed_mutex> meshLock,
             std::shared_ptr<const void> keepAlive);
    void addSample(const StrokeSample& sample);
    // Ends the stroke; `label` names its undo entry.
    void endStroke(std::string label);

    // ---- Any thread ----
    // True from beginStroke until the stroke's StrokeFinished callback has returned.
    bool strokeInProgress() const;
    // Waits until no stroke is in progress.
    void waitUntilIdle();

  private:
    struct Item {
        enum class Kind { Begin, Sample, End, Job } kind = Kind::Sample;
        StrokeSample sample;
        std::shared_ptr<MultiresMesh> mesh;
        std::size_t object = 0;
        StrokeSettings settings;
        Camera camera;
        std::shared_ptr<std::timed_mutex> meshLock;
        std::string label;
        std::unique_ptr<WorkerStroke> custom; // Begin of a WorkerStroke
        std::function<void()> job;            // Job
        std::shared_ptr<const void> keepAlive;
    };

    void run();
    void process(std::deque<Item>& batch);
    // Runs a job item now (no stroke open) and counts it done.
    void runJob(Item& item);
    // Runs `work`; if it throws, keeps the first failure for the open stroke's outcome and
    // stops the stroke taking samples.
    template <typename Work>
    bool guarded(Work&& work) {
        const ThreadFailure failure = runCatching(work);
        if (!failure.failed()) {
            return true;
        }
        if (!m_failure.failed()) {
            m_failure = failure;
        }
        m_started = false;
        return false;
    }
    // Turns the dirty leaves of the stroke's level into a patch for the sink.
    void flushPatch(uint64_t sourceNs);
    void push(Item item);

    PatchSink m_sink;
    StrokeFinished m_finished;

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::condition_variable m_idle;
    std::deque<Item> m_queue;
    int m_strokes = 0; // begun and not yet finished
    bool m_stop = false;

    // Worker thread only. The threads a stroke's stamp and stencil share their per-vertex
    // work with (dab_alpha.h), kept for the worker's lifetime: started by the first
    // stamped or stencilled dab large enough to share.
    WorkerPool m_pool;
    // The open stroke: m_engine, m_freeze for the Freeze brush, or m_custom.
    std::unique_ptr<StrokeEngine> m_engine;
    std::unique_ptr<FreezeStroke> m_freeze;
    std::unique_ptr<WorkerStroke> m_custom;
    std::shared_ptr<MultiresMesh> m_mesh;
    std::size_t m_object = 0;
    std::shared_ptr<std::timed_mutex> m_meshLock;
    bool m_open = false;         // a stroke has begun and not ended
    bool m_started = false;      // and it takes samples
    bool m_begun = false;        // its begin succeeded (it may have written since)
    ThreadFailure m_failure;     // what the open stroke threw
    std::deque<Item> m_deferred; // jobs queued while a stroke was open, run when it ends
    uint32_t m_batches = 0;
    double m_dabMs = 0.0;
    double m_patchMs = 0.0;
    uint64_t m_patchedVertices = 0;
    double m_lockWaitMs = 0.0;
    double m_samplesMs = 0.0;

    std::thread m_thread; // last: starts after every member above exists
};

} // namespace cumadh::sculpt
