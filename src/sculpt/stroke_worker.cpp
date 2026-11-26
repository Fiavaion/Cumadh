#include "sculpt/stroke_worker.h"

#include "core/bvh/vertex_patch.h"
#include "core/multires/multires_mesh.h"

#include <chrono>
#include <limits>
#include <utility>

namespace cumadh::sculpt {

uint64_t steadyNowNs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

StrokeWorker::StrokeWorker(PatchSink sink, StrokeFinished finished)
    : m_sink(std::move(sink)), m_finished(std::move(finished)), m_thread([this] { run(); }) {}

StrokeWorker::~StrokeWorker() {
    {
        const std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void StrokeWorker::push(Item item) {
    {
        const std::lock_guard lock(m_mutex);
        if (item.kind == Item::Kind::Begin || item.kind == Item::Kind::Job) {
            ++m_strokes;
        }
        m_queue.push_back(std::move(item));
    }
    m_wake.notify_all();
}

void StrokeWorker::beginStroke(std::shared_ptr<MultiresMesh> mesh, std::size_t object,
                               const StrokeSettings& settings, const Camera& camera,
                               std::shared_ptr<std::timed_mutex> meshLock) {
    Item item;
    item.kind = Item::Kind::Begin;
    item.mesh = std::move(mesh);
    item.object = object;
    item.settings = settings;
    item.camera = camera;
    item.meshLock = std::move(meshLock);
    push(std::move(item));
}

void StrokeWorker::beginStroke(std::unique_ptr<WorkerStroke> stroke, std::shared_ptr<MultiresMesh> mesh,
                               std::size_t object, std::shared_ptr<std::timed_mutex> meshLock) {
    Item item;
    item.kind = Item::Kind::Begin;
    item.custom = std::move(stroke);
    item.mesh = std::move(mesh);
    item.object = object;
    item.meshLock = std::move(meshLock);
    push(std::move(item));
}

void StrokeWorker::run(std::function<void()> job, std::shared_ptr<std::timed_mutex> meshLock,
                       std::shared_ptr<const void> keepAlive) {
    Item item;
    item.kind = Item::Kind::Job;
    item.job = std::move(job);
    item.meshLock = std::move(meshLock);
    item.keepAlive = std::move(keepAlive);
    push(std::move(item));
}

void StrokeWorker::addSample(const StrokeSample& sample) {
    Item item;
    item.kind = Item::Kind::Sample;
    item.sample = sample;
    push(std::move(item));
}

void StrokeWorker::endStroke(std::string label) {
    Item item;
    item.kind = Item::Kind::End;
    item.label = std::move(label);
    push(std::move(item));
}

bool StrokeWorker::strokeInProgress() const {
    const std::lock_guard lock(m_mutex);
    return m_strokes > 0;
}

void StrokeWorker::waitUntilIdle() {
    std::unique_lock lock(m_mutex);
    m_idle.wait(lock, [this] { return m_strokes == 0; });
}

void StrokeWorker::run() {
    for (;;) {
        std::deque<Item> batch;
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait(lock, [this] { return m_stop || !m_queue.empty(); });
            if (m_queue.empty()) {
                break; // stopping, and everything queued is done
            }
            batch.swap(m_queue);
        }
        process(batch);
    }
    if (m_open) { // a stroke begun but never ended: end it so its edits can be undone
        std::deque<Item> end(1);
        end.front().kind = Item::Kind::End;
        end.front().label = "Stroke";
        process(end);
    }
}

void StrokeWorker::runJob(Item& item) {
    ThreadFailure failure;
    {
        std::unique_lock<std::timed_mutex> jobLock;
        if (item.meshLock) {
            jobLock = std::unique_lock<std::timed_mutex>(*item.meshLock);
        }
        failure = runCatching(item.job);
    }
    item.keepAlive.reset();
    if (failure.failed() && m_finished) {
        // Reported like a stroke that did nothing, so the owner can say so.
        StrokeOutcome outcome;
        outcome.failure = failure;
        outcome.job = true;
        m_finished(outcome);
    }
    {
        const std::lock_guard lock(m_mutex);
        --m_strokes;
    }
    m_idle.notify_all();
}

void StrokeWorker::process(std::deque<Item>& batch) {
    using Clock = std::chrono::steady_clock;
    // Where this stroke's share of the batch began: the batch's start, or the end of the
    // stroke before it in the same batch. (TD-009: timing every stroke from the batch's
    // start counted a batch of several strokes several times over.)
    auto started = Clock::now();
    const auto milliseconds = [](Clock::duration d) {
        return std::chrono::duration<double, std::milli>(d).count();
    };
    ++m_batches;
    uint64_t sourceNs = std::numeric_limits<uint64_t>::max();
    std::unique_lock<std::timed_mutex> meshLock;
    const auto lockMesh = [&] {
        if (m_meshLock != nullptr && !meshLock.owns_lock()) {
            const auto waiting = Clock::now();
            meshLock = std::unique_lock<std::timed_mutex>(*m_meshLock);
            m_lockWaitMs += milliseconds(Clock::now() - waiting);
        }
    };
    for (Item& item : batch) {
        switch (item.kind) {
        case Item::Kind::Begin:
            m_mesh = std::move(item.mesh);
            m_object = item.object;
            m_meshLock = std::move(item.meshLock);
            m_open = true;
            m_started = false;
            m_failure = {};
            m_begun = false;
            lockMesh();
            guarded([&] {
                if (item.custom) { // a paint stroke (WorkerStroke)
                    m_custom = std::move(item.custom);
                    m_started = m_custom->begin(m_pool);
                } else if (item.settings.brush == BrushKind::Freeze) { // paints the mask (freeze_stroke.h)
                    m_freeze = std::make_unique<FreezeStroke>(*m_mesh, item.settings, item.camera);
                    m_started = m_freeze->begin();
                } else {
                    m_engine = std::make_unique<StrokeEngine>(*m_mesh, item.settings, item.camera, &m_pool);
                    m_started = m_engine->begin();
                }
            });
            m_begun = m_started;
            break;
        case Item::Kind::Sample:
            if (m_open && m_started) {
                lockMesh();
                const auto adding = Clock::now();
                guarded([&] {
                    if (m_engine) {
                        m_engine->add(item.sample.sample, item.sample.viewportPixels);
                    } else if (m_custom) {
                        m_custom->add(item.sample.sample, item.sample.viewportPixels);
                    } else {
                        m_freeze->add(item.sample.sample, item.sample.viewportPixels);
                    }
                });
                m_samplesMs += milliseconds(Clock::now() - adding);
                if (item.sample.receivedNs != 0 && item.sample.receivedNs < sourceNs) {
                    sourceNs = item.sample.receivedNs;
                }
            }
            break;
        case Item::Kind::Job:
            if (m_open) {
                // A stroke is open (the queue put this job behind its Begin): what the job
                // changes may be what the stroke is using. It runs once the stroke has ended.
                m_deferred.push_back(std::move(item));
                break;
            }
            if (meshLock.owns_lock()) {
                meshLock.unlock();
            }
            runJob(item);
            started = Clock::now();
            break;
        case Item::Kind::End: {
            if (!m_open) {
                break;
            }
            lockMesh();
            StrokeOutcome outcome;
            outcome.object = m_object;
            outcome.started = m_begun;
            const auto finishing = Clock::now();
            // A stroke that failed still finishes, so what it did before can be undone; a
            // finish that throws too leaves no record.
            guarded([&] {
                if (m_engine) {
                    outcome.delta = m_engine->finish(std::move(item.label));
                    outcome.stats = m_engine->stats();
                } else if (m_custom) {
                    outcome.delta = m_custom->finish(std::move(item.label));
                    outcome.stats = m_custom->stats();
                } else if (m_freeze) {
                    outcome.delta = m_freeze->finish(std::move(item.label));
                    outcome.stats = m_freeze->stats();
                }
            });
            const auto flushed = Clock::now();
            outcome.finishMs = milliseconds(flushed - finishing);
            m_dabMs += milliseconds(flushed - started);
            if (m_begun) {
                guarded([&] { flushPatch(sourceNs == std::numeric_limits<uint64_t>::max() ? 0 : sourceNs); });
            }
            m_patchMs += milliseconds(Clock::now() - flushed);
            outcome.batches = std::exchange(m_batches, 0);
            outcome.dabMs = std::exchange(m_dabMs, 0.0);
            outcome.patchMs = std::exchange(m_patchMs, 0.0);
            outcome.patchedVertices = std::exchange(m_patchedVertices, 0);
            outcome.lockWaitMs = std::exchange(m_lockWaitMs, 0.0);
            outcome.samplesMs = std::exchange(m_samplesMs, 0.0);
            outcome.failure = std::exchange(m_failure, {});
            sourceNs = std::numeric_limits<uint64_t>::max();
            m_engine.reset();
            m_freeze.reset();
            m_custom.reset();
            m_open = false;
            m_started = false;
            if (meshLock.owns_lock()) {
                meshLock.unlock();
            }
            outcome.mesh = std::move(m_mesh); // the delta points into it
            m_meshLock.reset();
            if (m_finished) {
                m_finished(outcome);
            }
            {
                const std::lock_guard lock(m_mutex);
                --m_strokes;
            }
            m_idle.notify_all();
            // The jobs that waited for this stroke, in the order they came.
            while (!m_deferred.empty()) {
                Item job = std::move(m_deferred.front());
                m_deferred.pop_front();
                runJob(job);
            }
            started = Clock::now();
            break;
        }
        }
    }
    if (m_open && m_started) {
        const auto flushed = Clock::now();
        m_dabMs += milliseconds(flushed - started);
        guarded([&] { flushPatch(sourceNs == std::numeric_limits<uint64_t>::max() ? 0 : sourceNs); });
        m_patchMs += milliseconds(Clock::now() - flushed);
    }
}

void StrokeWorker::flushPatch(uint64_t sourceNs) {
    if (m_custom) {
        m_custom->flush(sourceNs);
        return;
    }
    const std::size_t level = m_engine ? m_engine->level() : m_freeze->level();
    LevelBvh* bvh = m_mesh->levelBvh(level);
    if (bvh == nullptr) {
        return;
    }
    const std::vector<uint32_t> leaves = bvh->takeDirtyLeaves();
    if (leaves.empty() || !m_sink) {
        return;
    }
    auto patch = std::make_shared<const VertexPatch>(makeVertexPatch(m_mesh->level(level), *bvh, leaves));
    m_patchedVertices += patch->positions.size();
    m_sink(m_object, std::move(patch), sourceNs);
}

} // namespace cumadh::sculpt
