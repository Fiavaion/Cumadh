// RenderThread's benchmark records and GPU frame timing (render_thread.h): taken on the
// render thread through call(), so they never race the frames that write them. Split from
// render_thread.cpp.

#include "app/viewport/render_thread.h"

#include "gpu/device.h"
#include "gpu/timestamps.h"

#include <spdlog/spdlog.h>

#include <string>
#include <utility>

namespace cumadh::app {

std::vector<double> RenderThread::takePatchUploadTimes() {
    std::vector<double> times;
    call([&](RenderContext*) { times = std::exchange(m_patchUploadMs, {}); });
    return times;
}

std::vector<double> RenderThread::takePatchComputeTimes() {
    const std::lock_guard lock(m_mutex);
    return std::exchange(m_patchComputeMs, {});
}

std::vector<double> RenderThread::takePatchQueueTimes() {
    std::vector<double> times;
    call([&](RenderContext*) { times = std::exchange(m_patchQueueMs, {}); });
    return times;
}

std::vector<FrameStages> RenderThread::takeFrameStages() {
    std::vector<FrameStages> stages;
    call([&](RenderContext*) { stages = std::exchange(m_frameStages, {}); });
    return stages;
}

std::vector<double> RenderThread::takePatchLatencies() {
    std::vector<double> latencies;
    call([&](RenderContext*) { latencies = std::exchange(m_patchLatencyMs, {}); });
    return latencies;
}

bool RenderThread::setFrameTiming(bool on) {
    bool ok = false;
    call([&](RenderContext* context) {
        m_gpuFrameTimes.clear();
        if (context == nullptr) {
            ok = !on;
            return;
        }
        context->device.waitIdle(); // frames in flight still write to the old query pool
        for (FrameSlot& slot : m_slots) {
            slot.timed = false;
        }
        m_frameTimer.reset();
        if (!on) {
            ok = true;
            return;
        }
        std::string error;
        m_frameTimer = gpu::TimestampQueries::create(context->device, FramePacer::kMaxFramesInFlight, error);
        if (!m_frameTimer) {
            spdlog::warn("Frame timing unavailable: {}", error);
        }
        ok = m_frameTimer != nullptr;
    });
    return ok;
}

std::vector<double> RenderThread::takeGpuFrameTimes() {
    std::vector<double> times;
    call([&](RenderContext*) { times = std::exchange(m_gpuFrameTimes, {}); });
    return times;
}

} // namespace cumadh::app
