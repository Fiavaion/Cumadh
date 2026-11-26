// RenderThread's GPU paint jobs (render_thread.h, render/paint_engine.h; ADR-023): queued by
// any thread, run on this thread before the next frame, each in a submission of its own.
// Split from render_thread.cpp.

#include "app/viewport/render_thread.h"

#include "core/math/run_catching.h"

#include <spdlog/spdlog.h>

#include <chrono>
#include <mutex>
#include <utility>

namespace cumadh::app {
namespace {

uint64_t nowNs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

} // namespace

void RenderThread::postPaintJob(std::shared_ptr<render::PaintJob> job, uint64_t sourceNs) {
    if (!job) {
        return;
    }
    {
        const std::lock_guard lock(m_mutex);
        if (m_finished) {
            return; // no renderer: dropping the job fails its readback
        }
        const uint64_t now = nowNs();
        m_paintJobs.push_back(QueuedPaintJob{std::move(job), sourceNs, now});
        if (sourceNs != 0) {
            m_strokeInputNs.store(now); // pen input: one frame in flight (ADR-032)
            record(m_patchComputeMs, now > sourceNs ? static_cast<double>(now - sourceNs) / 1e6 : 0.0);
        }
        m_frameRequested = true;
    }
    m_wake.notify_all();
}

void RenderThread::runPaintJobs(std::vector<QueuedPaintJob>& jobs) {
    for (QueuedPaintJob& queued : jobs) {
        if (!m_paintEngine) {
            ++m_paintJobsRefused;
            continue; // dropped below: its readback reports the failure
        }
        std::string error;
        bool ran = false;
        // Nothing may leave the render thread's function (M4 review B1): a job that runs out
        // of memory is refused like any other, and its readback reports the failure.
        if (const ThreadFailure failure = runCatching([&] { ran = m_paintEngine->run(*queued.job, error); });
            failure.failed()) {
            error = failure.describe();
        }
        if (!ran) {
            ++m_paintJobsRefused;
            spdlog::warn("A paint job was not run: {}", error);
            continue;
        }
        if (queued.sourceNs != 0 && (m_paintSourceNs == 0 || queued.sourceNs < m_paintSourceNs)) {
            m_paintSourceNs = queued.sourceNs;
        }
        if (m_paintPostedNs == 0 || queued.postedNs < m_paintPostedNs) {
            m_paintPostedNs = queued.postedNs;
        }
    }
    jobs.clear();
}

std::vector<render::PaintEngine::Timing> RenderThread::takePaintGpuTimes() {
    std::vector<render::PaintEngine::Timing> times;
    call([&](RenderContext*) {
        if (m_paintEngine) {
            m_paintEngine->waitIdle();
            times = m_paintEngine->takeTimings();
        }
    });
    return times;
}

} // namespace cumadh::app
