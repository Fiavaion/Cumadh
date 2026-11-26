// RenderThread's paint texture patches (render_thread.h, render/live_texture.h; ADR-019 as
// amended by the M4 paint slice): queued by any thread, recorded into the next frame after
// its materials are set, through the frame slot's own staging buffer, so nothing waits
// (LESSON-PERF-006). Split from render_thread.cpp.

#include "app/viewport/render_thread.h"

#include "gpu/device.h"
#include "render/live_texture.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>

namespace cumadh::app {

void RenderThread::postTexturePatch(std::shared_ptr<const render::TexturePatch> patch, uint64_t sourceNs) {
    if (!patch) {
        return;
    }
    {
        const std::lock_guard lock(m_mutex);
        if (m_finished) {
            return; // no renderer: the paint side sends everything again to the next one
        }
        const auto nowNs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                     std::chrono::steady_clock::now().time_since_epoch())
                                                     .count());
        m_texturePatches.push_back(QueuedTexturePatch{std::move(patch), sourceNs, nowNs});
        if (sourceNs != 0) {
            m_strokeInputNs.store(nowNs); // pen input: one frame in flight (ADR-032)
            record(m_patchComputeMs, nowNs > sourceNs ? static_cast<double>(nowNs - sourceNs) / 1e6 : 0.0);
        }
        m_frameRequested = true;
    }
    m_wake.notify_all();
}

uint64_t RenderThread::recordTexturePatches(FrameSlot& slot, uint64_t& earliestPosted) {
    earliestPosted = 0;
    if (m_pendingTexturePatches.empty()) {
        return 0;
    }
    const auto start = std::chrono::steady_clock::now();
    render::LiveTextureStore& store = m_renderer->liveTextures();
    // Ready: the texture's image exists (a material uses it). Gone: dropped. Otherwise the
    // patch waits, and so does every later patch of its texture, keeping their order.
    std::vector<const render::TexturePatch*> ready;
    std::vector<QueuedTexturePatch> waiting;
    std::vector<const render::LiveTexture*> blocked;
    uint64_t earliestSource = 0;
    std::vector<QueuedTexturePatch> recorded;
    for (QueuedTexturePatch& queued : m_pendingTexturePatches) {
        const std::shared_ptr<const render::LiveTexture> texture = queued.patch->texture.lock();
        if (!texture) {
            continue;
        }
        const bool isBlocked = std::find(blocked.begin(), blocked.end(), texture.get()) != blocked.end();
        if (isBlocked || !store.has(texture.get())) {
            if (!isBlocked) {
                blocked.push_back(texture.get());
            }
            waiting.push_back(std::move(queued));
            continue;
        }
        if (queued.sourceNs != 0 && (earliestSource == 0 || queued.sourceNs < earliestSource)) {
            earliestSource = queued.sourceNs;
        }
        if (earliestPosted == 0 || queued.postedNs < earliestPosted) {
            earliestPosted = queued.postedNs;
        }
        ready.push_back(queued.patch.get());
        recorded.push_back(std::move(queued)); // alive until the copies are recorded
    }
    m_pendingTexturePatches = std::move(waiting);
    if (ready.empty()) {
        return 0;
    }
    const std::size_t bytes = render::LiveTextureStore::stagingBytes(ready);
    if (bytes > 0) {
        if (!slot.textureStaging || slot.textureStaging.size() < bytes) {
            // Grown to the largest batch so far: a few megabytes for a dab at 8 k.
            constexpr VkDeviceSize kMinimum = VkDeviceSize{4} << 20;
            slot.textureStaging =
                m_device->createBuffer(std::max<VkDeviceSize>(bytes, kMinimum),
                                       VK_BUFFER_USAGE_TRANSFER_SRC_BIT, gpu::MemoryUsage::Upload);
        }
        if (!slot.textureStaging || !store.record(slot.commands, slot.textureStaging, ready)) {
            spdlog::warn("A paint texture update of {} bytes could not be recorded and was dropped", bytes);
        }
    }
    record(m_patchUploadMs,
           std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    return earliestSource;
}

} // namespace cumadh::app
