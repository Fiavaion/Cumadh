#include "app/viewport/render_thread.h"

#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/mesh/mesh.h"
#include "gpu/device.h"
#include "gpu/swapchain.h"
#include "gpu/timestamps.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <exception>
#include <iterator>
#include <limits>
#include <memory>
#include <utility>

namespace cre::app {
namespace {

// Frame slots; while pen input arrives only one frame is in flight (ADR-032).
constexpr uint32_t kFramesInFlight = FramePacer::kMaxFramesInFlight;
// Frame stage records kept until a benchmark takes them; an app that never does stops at this.
constexpr std::size_t kMaxFrameStages = 100'000;
// Short, so a thread waiting for an image notices a stop request quickly.
constexpr uint64_t kAcquireTimeoutNs = 100'000'000;

uint64_t steadyNs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

double msBetween(uint64_t fromNs, uint64_t toNs) {
    return toNs > fromNs ? static_cast<double>(toNs - fromNs) / 1e6 : 0.0;
}

void runJob(const RenderThread::Job& job, RenderContext* context) {
    try {
        job(context);
    } catch (const std::exception& e) {
        spdlog::error("A render-thread job failed: {}", e.what());
    }
}

} // namespace

// The objects one frame in flight uses; kFramesInFlight of them take turns.
RenderThread::RenderThread(Setup setup, Callbacks callbacks)
    : m_setup(std::move(setup)), m_callbacks(std::move(callbacks)), m_state(m_setup.state),
      m_frameRequested(true) {
    m_thread = std::thread([this] { run(); });
}

RenderThread::~RenderThread() {
    if (m_thread.joinable()) {
        {
            const std::lock_guard lock(m_mutex);
            m_stopRequested = true;
        }
        m_wake.notify_all();
        m_thread.join();
    }
}

bool RenderThread::stop(std::chrono::milliseconds timeout) {
    if (!m_thread.joinable()) {
        return true;
    }
    std::unique_lock lock(m_mutex);
    m_stopRequested = true;
    m_wake.notify_all();
    if (m_exit.wait_for(lock, timeout, [this] { return m_exited; })) {
        lock.unlock();
        m_thread.join(); // returns at once: run() has finished
        return true;
    }
    lock.unlock();
    spdlog::error("The viewport's render thread did not stop within {} ms (stuck in the graphics "
                  "driver?); it is left running and its GPU device is not destroyed",
                  timeout.count());
    {
        const std::lock_guard callbackLock(m_callbackMutex);
        m_callbacksArmed = false; // its owner may be gone by the time it reports anything
    }
    m_thread.detach();
    return false;
}

bool RenderThread::stopRequested() const {
    const std::lock_guard lock(m_mutex);
    return m_stopRequested;
}

template <typename Report>
void RenderThread::report(const Report& callback) {
    const std::lock_guard lock(m_callbackMutex);
    if (m_callbacksArmed) {
        callback();
    }
}

void RenderThread::setState(const FrameState& state, bool drawFrame) {
    {
        const std::lock_guard lock(m_mutex);
        m_state = state;
        m_frameRequested = m_frameRequested || drawFrame;
    }
    m_wake.notify_all();
}

void RenderThread::post(Job job) {
    {
        const std::lock_guard lock(m_mutex);
        if (!m_finished) {
            m_jobs.push_back(std::move(job));
            m_wake.notify_all();
            return;
        }
    }
    runJob(job, nullptr);
}

void RenderThread::postVertexPatch(std::size_t object, std::shared_ptr<const VertexPatch> patch,
                                   uint64_t sourceNs) {
    {
        const std::lock_guard lock(m_mutex);
        if (m_finished) {
            return; // no renderer: nothing to patch
        }
        const auto nowNs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                     std::chrono::steady_clock::now().time_since_epoch())
                                                     .count());
        m_patches.push_back(QueuedPatch{object, std::move(patch), sourceNs, nowNs});
        if (sourceNs != 0) {
            m_strokeInputNs.store(nowNs); // pen input: one frame in flight (ADR-032)
            m_patchComputeMs.push_back(nowNs > sourceNs ? static_cast<double>(nowNs - sourceNs) / 1e6 : 0.0);
        }
        m_frameRequested = true; // a patch is there to be seen
    }
    m_wake.notify_all();
}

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

bool RenderThread::call(const Job& job, std::chrono::milliseconds timeout) {
    // Shared with the posted job, which may outlive this call if it is cancelled.
    struct Call {
        enum class Stage { Pending, Running, Done, Cancelled };
        std::mutex mutex;
        std::condition_variable changed;
        Stage stage = Stage::Pending;
        std::exception_ptr error;
    };
    const auto shared = std::make_shared<Call>();
    post([shared, &job](RenderContext* context) {
        {
            const std::lock_guard lock(shared->mutex);
            if (shared->stage == Call::Stage::Cancelled) {
                return; // the caller has returned: `job` and what it refers to are gone
            }
            shared->stage = Call::Stage::Running;
        }
        std::exception_ptr error;
        try {
            job(context);
        } catch (...) {
            error = std::current_exception(); // rethrown to the caller below
        }
        {
            const std::lock_guard lock(shared->mutex);
            shared->stage = Call::Stage::Done;
            shared->error = error;
        }
        shared->changed.notify_all();
    });

    std::unique_lock lock(shared->mutex);
    if (!shared->changed.wait_for(lock, timeout, [&] { return shared->stage != Call::Stage::Pending; })) {
        shared->stage = Call::Stage::Cancelled;
        spdlog::error("The viewport's render thread did not take a job within {} ms (stuck in the "
                      "graphics driver?); the job was cancelled",
                      timeout.count());
        return false;
    }
    shared->changed.wait(lock, [&] { return shared->stage == Call::Stage::Done; });
    if (shared->error) {
        std::rethrow_exception(shared->error);
    }
    return true;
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
        m_frameTimer = gpu::TimestampQueries::create(context->device, kFramesInFlight, error);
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

// ---- The thread ---------------------------------------------------------------

void RenderThread::run() {
    bool running = start();
    while (running) {
        std::unique_lock lock(m_mutex);
        const auto canDraw = [this] {
            return m_frameRequested && m_state.exposed && m_state.pixelSize.width > 0 &&
                   m_state.pixelSize.height > 0;
        };
        const auto hasWork = [this] {
            return m_stopRequested || !m_jobs.empty() || !m_patches.empty() || !m_paintJobs.empty();
        };
        // A frame waits for the pacer (ADR-032: at most two starts per refresh when present
        // does not pace); jobs, patches and paint jobs do not, so paint runs meanwhile.
        const auto frameDue = [this] { return steadyNs() >= m_pacer.nextFrameAtNs(m_state.refreshHz); };
        while (!hasWork() && !(canDraw() && frameDue())) {
            if (canDraw()) {
                const uint64_t due = m_pacer.nextFrameAtNs(m_state.refreshHz);
                const uint64_t now = steadyNs();
                m_wake.wait_for(lock, std::chrono::nanoseconds(due > now ? due - now : 0));
            } else {
                m_wake.wait(lock);
            }
        }
        if (m_stopRequested) {
            break;
        }
        std::deque<Job> jobs;
        jobs.swap(m_jobs);
        PatchQueue patches;
        patches.swap(m_patches);
        std::vector<QueuedPaintJob> paintJobs;
        paintJobs.swap(m_paintJobs);
        const bool frame = canDraw() && frameDue();
        FrameState state = m_state;
        const bool readback = frame && m_readbackRequested;
        if (frame) {
            m_frameRequested = false;
            m_readbackRequested = false;
        }
        lock.unlock();

        if (!jobs.empty() || !patches.empty() || !paintJobs.empty()) {
            RenderContext context{*m_device, *m_renderer};
            for (const Job& job : jobs) {
                runJob(job, &context); // uploads land before the frame that shows them
            }
            runPaintJobs(paintJobs); // submitted now, before the frame that shows them
            // Copied by the next frame, after the jobs: a level just uploaded refuses older
            // patches then.
            m_pendingPatches.insert(m_pendingPatches.end(), std::make_move_iterator(patches.begin()),
                                    std::make_move_iterator(patches.end()));
            if (!frame) {
                continue;
            }
            // The UI thread may have handed over new state for the new meshes while the
            // jobs ran (a new scene's visibility, a camera framed on it): draw with that,
            // never new meshes with the state of the old ones.
            const std::lock_guard relock(m_mutex);
            state = m_state;
            if (!state.exposed || state.pixelSize.width == 0 || state.pixelSize.height == 0) {
                m_frameRequested = true; // drawn when it is shown again
                m_readbackRequested = m_readbackRequested || readback;
                continue;
            }
        }
        if (!frame) {
            continue;
        }
        switch (drawFrame(state, readback)) {
        case FrameResult::Presented:
        case FrameResult::Skipped: break;
        case FrameResult::Retry: {
            const std::lock_guard relock(m_mutex);
            m_frameRequested = true;
            m_readbackRequested = m_readbackRequested || readback;
            break;
        }
        case FrameResult::Stop: running = false; break;
        }
    }
    shutDown();
    {
        const std::lock_guard lock(m_mutex);
        m_exited = true;
    }
    m_exit.notify_all(); // the last use of this object on this thread
}

bool RenderThread::start() {
    std::string error;
    gpu::SurfaceDeviceCreateInfo info;
    info.getInstanceProcAddr = m_setup.getInstanceProcAddr;
    info.instance = m_setup.instance;
    info.surface = m_setup.surface;
    m_device = gpu::Device::createForSurface(info, error);
    if (m_device) {
        m_swapchain = gpu::Swapchain::create(*m_device, m_setup.surface, m_setup.presentPreference, error);
    }
    if (m_swapchain) {
        m_renderer = render::Renderer::create(*m_device, m_swapchain->format(), error);
    }
    const gpu::DeviceFunctions* vk = m_device ? &m_device->vk() : nullptr;
    m_slots.resize(m_renderer ? kFramesInFlight : 0);
    for (FrameSlot& slot : m_slots) {
        VkCommandPoolCreateInfo poolInfo = {};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = m_device->queueFamilyIndex();
        VkCommandBufferAllocateInfo bufferInfo = {};
        bufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        bufferInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        bufferInfo.commandBufferCount = 1;
        VkFenceCreateInfo fenceInfo = {};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT; // the first wait returns at once
        VkSemaphoreCreateInfo semaphoreInfo = {};
        semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        const VkDevice device = m_device->handle();
        bool ok = vk->vkCreateCommandPool(device, &poolInfo, nullptr, &slot.pool) == VK_SUCCESS;
        bufferInfo.commandPool = slot.pool;
        ok = ok && vk->vkAllocateCommandBuffers(device, &bufferInfo, &slot.commands) == VK_SUCCESS;
        ok = ok && vk->vkCreateFence(device, &fenceInfo, nullptr, &slot.fence) == VK_SUCCESS;
        ok = ok && vk->vkCreateSemaphore(device, &semaphoreInfo, nullptr, &slot.imageReady) == VK_SUCCESS;
        if (!ok) {
            error = "could not create the per-frame command buffers";
            m_renderer.reset();
            break;
        }
    }
    if (!m_renderer) {
        spdlog::error("The renderer could not start: {}", error);
        report([&] { m_callbacks.failed(RenderFailure::Start, error); });
        return false;
    }

    RenderInfo started;
    m_paintEngine = render::PaintEngine::create(*m_device, m_renderer->liveTextures(), started.paintWhy,
                                                m_setup.paintBudget);
    if (m_paintEngine) {
        started.gpuPainting = true;
        started.paintBudget = m_paintEngine->info();
    } else {
        spdlog::warn("Painting runs on the CPU: {}", started.paintWhy);
    }
    started.properties = m_device->properties();
    started.colorFormat = m_swapchain->format();
    started.readbackSupported = m_swapchain->transferSource();
    started.presentMode = gpu::presentModeName(m_swapchain->presentMode());
    started.presentPaces = m_swapchain->presentPaces();
    m_pacer.setPresentPaces(started.presentPaces);
    started.deviceLocalBytes = m_device->largestDeviceLocalHeap();
    const VkPhysicalDeviceProperties& props = started.properties;
    spdlog::info("Vulkan device: {} (API {}.{}.{}), rendering on its own thread, {} present{}",
                 props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
                 VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion),
                 started.presentMode, started.presentPaces ? "" : ", paced to two frames per refresh");
    report([&] { m_callbacks.started(started); });

    if (!m_setup.meshes.empty()) {
        // A stroke or an undo that runs while the thread (re)starts writes these meshes:
        // wait for it (ADR-011), but not past a stop request.
        std::unique_lock<std::timed_mutex> meshLock;
        if (m_setup.meshLock) {
            meshLock = std::unique_lock<std::timed_mutex>(*m_setup.meshLock, std::defer_lock);
            while (!meshLock.try_lock_for(std::chrono::milliseconds(50))) {
                if (stopRequested()) {
                    return true;
                }
            }
        }
        std::vector<render::MeshSource> meshes;
        for (const MeshUpload& mesh : m_setup.meshes) {
            meshes.push_back({mesh.mesh.get(), mesh.order.get()});
        }
        std::string uploadError;
        bool uploaded = false;
        try {
            // A stop request (the window closing) lands between objects, not after all
            // of them; one large object still uploads to the end (TD-001).
            uploaded = m_renderer->setMeshes(meshes, uploadError, [this] { return stopRequested(); });
        } catch (const std::bad_alloc&) {
            uploadError = "not enough memory";
        }
        if (!uploaded && !stopRequested()) {
            report([&] { m_callbacks.failed(RenderFailure::Upload, uploadError); });
        }
        m_setup.meshes.clear(); // the viewport holds its own references
    }
    return true;
}

uint64_t RenderThread::recordPatches(FrameSlot& slot, uint64_t& earliestPosted) {
    earliestPosted = 0;
    if (m_pendingPatches.empty()) {
        return 0;
    }
    const auto start = std::chrono::steady_clock::now();
    PatchQueue patches;
    patches.swap(m_pendingPatches);
    std::vector<std::size_t> objects;
    uint64_t earliestSource = 0;
    for (const QueuedPatch& queued : patches) {
        if (queued.sourceNs != 0 && (earliestSource == 0 || queued.sourceNs < earliestSource)) {
            earliestSource = queued.sourceNs;
        }
        if (earliestPosted == 0 || queued.postedNs < earliestPosted) {
            earliestPosted = queued.postedNs;
        }
        if (std::find(objects.begin(), objects.end(), queued.object) == objects.end()) {
            objects.push_back(queued.object);
        }
    }
    // Merged per object (the newest data per leaf); the writes point into `merged` or
    // into the queued patches, both alive until the copies are recorded.
    std::vector<VertexPatch> merged;
    merged.reserve(objects.size());
    std::vector<gpu::BufferWrite> writes;
    std::deque<render::ExtraPatch> extras; // the UV seams' copies of patched vertices (gpu_mesh.h)
    std::vector<const VertexPatch*> ofObject;
    for (const std::size_t object : objects) {
        ofObject.clear();
        for (const QueuedPatch& queued : patches) {
            if (queued.object == object) {
                ofObject.push_back(queued.patch.get());
            }
        }
        // One patch (a layer toggle's may carry a million vertices) is written as it is;
        // several are merged first.
        const VertexPatch* patch = ofObject.front();
        if (ofObject.size() > 1) {
            merged.push_back(mergeVertexPatches(ofObject));
            patch = &merged.back();
        }
        if (!patch->empty() && !m_renderer->vertexPatchWrites(object, *patch, writes, extras)) {
            spdlog::warn(
                "A vertex update of object {} did not match its buffers (another level is shown) and "
                "was dropped",
                object);
        }
    }
    VkDeviceSize bytes = 0;
    for (const gpu::BufferWrite& write : writes) {
        bytes += write.data.size();
    }
    if (bytes > 0) {
        if (!slot.staging || slot.staging.size() < bytes) {
            // Grown to the largest batch so far (a few hundred kilobytes for a dab).
            constexpr VkDeviceSize kMinimum = VkDeviceSize{1} << 20;
            slot.staging = m_device->createBuffer(std::max(bytes, kMinimum), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                  gpu::MemoryUsage::Upload);
        }
        if (!slot.staging || !m_device->recordRegionCopies(slot.commands, slot.staging, writes)) {
            spdlog::warn("A vertex update of {} bytes could not be recorded and was dropped", bytes);
        }
    }
    m_patchUploadMs.push_back(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    return earliestSource;
}

RenderThread::FrameResult RenderThread::drawFrame(const FrameState& state, bool readback) {
    bool zeroSize = false;
    if (!ensureSwapchain(state, zeroSize)) {
        return FrameResult::Stop;
    }
    if (zeroSize) {
        return FrameResult::Skipped; // minimised; the next resize asks for a frame
    }
    if (std::string error; !m_renderer->setStencilImage(state.stencil.image, error)) {
        spdlog::warn("The stencil is not shown in the viewport: {}", error);
    }
    if (std::string error; !m_renderer->setEnvironment(state.environment, error)) {
        spdlog::warn("The environment is not shown in the viewport: {}", error);
    }
    if (std::string error; !m_renderer->setGuideLines(state.guideLines, error)) {
        spdlog::warn("The guide curves are not shown in the viewport: {}", error);
    }
    if (std::string error; !m_renderer->setMaterials(state.materials, error)) {
        spdlog::warn("A material is not shown as it should be: {}", error);
    }
    const gpu::DeviceFunctions& vk = m_device->vk();
    const VkDevice device = m_device->handle();
    FrameStages stages;
    const uint64_t frameStart = steadyNs();
    stages.intervalMs = m_lastFrameStartNs != 0 ? msBetween(m_lastFrameStartNs, frameStart) : 0.0;
    m_lastFrameStartNs = frameStart;
    m_pacer.frameStarted(frameStart);
    if (const uint64_t strokeNs = m_strokeInputNs.load(); strokeNs != 0) {
        m_pacer.strokeInput(strokeNs);
    }
    stages.framesInFlight = m_pacer.framesInFlight(frameStart);
    const uint32_t slotIndex = static_cast<uint32_t>(m_frameNumber % kFramesInFlight);
    FrameSlot& slot = m_slots[slotIndex];
    const auto lost = [this](const char* what) {
        spdlog::error("The viewport stopped rendering: {}", what);
        report([&] { m_callbacks.failed(RenderFailure::Lost, what); });
        return FrameResult::Stop;
    };

    // While stroking (one frame in flight) wait for every earlier frame, so the patches
    // latched below are not queued behind a frame that cannot show them (ADR-032).
    std::vector<VkFence> fences{slot.fence};
    if (stages.framesInFlight < kFramesInFlight) {
        fences.clear();
        for (const FrameSlot& each : m_slots) {
            fences.push_back(each.fence);
        }
    }
    if (vk.vkWaitForFences(device, static_cast<uint32_t>(fences.size()), fences.data(), VK_TRUE,
                           std::numeric_limits<uint64_t>::max()) != VK_SUCCESS) {
        return lost("the GPU device was lost");
    }
    const uint64_t fencesDone = steadyNs();
    stages.fenceWaitMs = msBetween(frameStart, fencesDone);
    if (slot.timed && m_frameTimer) { // that frame has finished, so its time is ready
        if (const std::optional<double> ms = m_frameTimer->read(slotIndex)) {
            m_gpuFrameTimes.push_back(*ms);
        }
    }
    slot.timed = false;

    uint32_t imageIndex = 0;
    switch (m_swapchain->acquire(slot.imageReady, kAcquireTimeoutNs, imageIndex)) {
    case gpu::SwapchainStatus::Ok: break;
    case gpu::SwapchainStatus::OutOfDate: m_swapchainDirty = true; return FrameResult::Retry;
    case gpu::SwapchainStatus::Timeout: return FrameResult::Retry;
    case gpu::SwapchainStatus::SurfaceLost: return lost("the window surface was lost");
    case gpu::SwapchainStatus::ZeroSize:
    case gpu::SwapchainStatus::Failed: return lost("no swapchain image could be acquired");
    }
    stages.acquireMs = msBetween(fencesDone, steadyNs());

    const bool copyBack = readback && m_swapchain->transferSource();
    vk.vkResetFences(device, 1, &slot.fence);
    vk.vkResetCommandBuffer(slot.commands, 0);
    VkCommandBufferBeginInfo beginInfo = {};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.vkBeginCommandBuffer(slot.commands, &beginInfo);
    std::vector<QueuedPaintJob> lateJobs;
    Camera camera = state.camera;
    render::BrushCursor cursor = state.cursor;
    {
        // Patches that arrived while this thread waited for the fences and the image go
        // into this frame, not the next one; so do the newest camera and brush cursor, so
        // the ring under the pen is drawn with the patch it made (late latching, ADR-032).
        const std::lock_guard lock(m_mutex);
        if (m_state.pixelSize.width == state.pixelSize.width &&
            m_state.pixelSize.height == state.pixelSize.height) {
            camera = m_state.camera;
            cursor = m_state.cursor;
        }
        m_pendingPatches.insert(m_pendingPatches.end(), std::make_move_iterator(m_patches.begin()),
                                std::make_move_iterator(m_patches.end()));
        m_patches.clear();
        m_pendingTexturePatches.insert(m_pendingTexturePatches.end(),
                                       std::make_move_iterator(m_texturePatches.begin()),
                                       std::make_move_iterator(m_texturePatches.end()));
        m_texturePatches.clear();
        lateJobs.swap(m_paintJobs);
    }
    runPaintJobs(lateJobs); // paint that arrived meanwhile is submitted before this frame
    // Both before the draws that show them; latency from the earliest sample behind either.
    uint64_t patchPosted = 0;
    uint64_t patchSource = recordPatches(slot, patchPosted);
    uint64_t texturePosted = 0;
    const uint64_t textureSource = recordTexturePatches(slot, texturePosted);
    if (textureSource != 0 && (patchSource == 0 || textureSource < patchSource)) {
        patchSource = textureSource;
    }
    if (texturePosted != 0 && (patchPosted == 0 || texturePosted < patchPosted)) {
        patchPosted = texturePosted;
    }
    if (m_paintSourceNs != 0 && (patchSource == 0 || m_paintSourceNs < patchSource)) {
        patchSource = m_paintSourceNs;
    }
    if (m_paintPostedNs != 0 && (patchPosted == 0 || m_paintPostedNs < patchPosted)) {
        patchPosted = m_paintPostedNs;
    }
    m_paintSourceNs = 0;
    m_paintPostedNs = 0;
    render::FrameTarget target;
    target.image = m_swapchain->image(imageIndex);
    target.view = m_swapchain->view(imageIndex);
    target.extent = m_swapchain->extent();
    target.finalLayout = copyBack ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    if (m_frameTimer) {
        m_frameTimer->begin(slot.commands, slotIndex);
        slot.timed = true;
    }
    m_renderer->record(slot.commands, target, camera, state.options, state.visible, cursor, state.stencil);
    if (m_frameTimer) {
        m_frameTimer->end(slot.commands, slotIndex);
    }
    if (copyBack) {
        recordReadback(slot.commands, target.image);
    }
    vk.vkEndCommandBuffer(slot.commands);

    // The renderer's first write to the image is at colour-attachment output.
    const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkSemaphore renderFinished = m_swapchain->renderFinished(imageIndex);
    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &slot.imageReady;
    submitInfo.pWaitDstStageMask = &waitStage;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &slot.commands;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &renderFinished;
    if (vk.vkQueueSubmit(m_device->queue(), 1, &submitInfo, slot.fence) != VK_SUCCESS) {
        return lost("a frame could not be submitted");
    }
    ++m_frameNumber;
    if (patchSource != 0) {
        const auto nowNs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                     std::chrono::steady_clock::now().time_since_epoch())
                                                     .count());
        m_patchLatencyMs.push_back(nowNs > patchSource ? static_cast<double>(nowNs - patchSource) / 1e6
                                                       : 0.0);
        m_patchQueueMs.push_back(nowNs > patchPosted ? static_cast<double>(nowNs - patchPosted) / 1e6 : 0.0);
    }

    const uint64_t presentStart = steadyNs();
    const gpu::SwapchainStatus presented = m_swapchain->present(imageIndex); // FIFO may block here
    stages.presentMs = msBetween(presentStart, steadyNs());
    if (patchSource != 0 && m_frameStages.size() < kMaxFrameStages) { // benchmarks take them
        m_frameStages.push_back(stages);
    }
    switch (presented) {
    case gpu::SwapchainStatus::Ok:
    case gpu::SwapchainStatus::Timeout: break;
    case gpu::SwapchainStatus::OutOfDate:
    case gpu::SwapchainStatus::ZeroSize: {
        // The window changed under this frame: rebuild and draw again, even if the
        // UI thread has no event to report (e.g. a DPI or monitor change).
        m_swapchainDirty = true;
        const std::lock_guard lock(m_mutex);
        m_frameRequested = true;
        break;
    }
    case gpu::SwapchainStatus::SurfaceLost: return lost("the window surface was lost");
    case gpu::SwapchainStatus::Failed: return lost("a frame could not be presented");
    }

    if (readback) {
        vk.vkWaitForFences(device, 1, &slot.fence, VK_TRUE, std::numeric_limits<uint64_t>::max());
        decodeReadback();
    }
    report([&] { m_callbacks.framePresented(); });
    return FrameResult::Presented;
}

bool RenderThread::ensureSwapchain(const FrameState& state, bool& zeroSize) {
    const bool sizeChanged =
        state.pixelSize.width != m_requestedSize.width || state.pixelSize.height != m_requestedSize.height;
    if (!m_swapchainDirty && !sizeChanged && m_swapchain->valid() &&
        m_swapchain->matchesSurface(state.pixelSize)) {
        return true;
    }
    m_requestedSize = state.pixelSize;
    switch (m_swapchain->resize(state.pixelSize)) {
    case gpu::SwapchainStatus::Ok: break;
    case gpu::SwapchainStatus::ZeroSize:
        m_renderer->releaseTargets();
        m_swapchainDirty = true;
        zeroSize = true;
        return true;
    case gpu::SwapchainStatus::SurfaceLost:
        report([&] { m_callbacks.failed(RenderFailure::Lost, "the window surface was lost"); });
        return false;
    default:
        report([&] { m_callbacks.failed(RenderFailure::Lost, "the swapchain could not be created"); });
        return false;
    }
    m_swapchainDirty = false;
    if (!m_renderer->resize(m_swapchain->extent())) {
        spdlog::error("The viewport's render targets could not be allocated");
        report([&] { m_callbacks.failed(RenderFailure::Memory, "no GPU memory for the render targets"); });
        return false;
    }
    return true;
}

// Destroys everything in dependency order once the GPU is idle, then answers any jobs
// still queued with "no renderer".
void RenderThread::shutDown() {
    if (m_device) {
        m_device->waitIdle();
        m_readbackBuffer = gpu::Buffer{};
        m_frameTimer.reset();
        m_paintEngine.reset(); // before the renderer: it draws into the renderer's paint textures
        const gpu::DeviceFunctions& vk = m_device->vk();
        for (const FrameSlot& slot : m_slots) {
            if (slot.imageReady != VK_NULL_HANDLE) {
                vk.vkDestroySemaphore(m_device->handle(), slot.imageReady, nullptr);
            }
            if (slot.fence != VK_NULL_HANDLE) {
                vk.vkDestroyFence(m_device->handle(), slot.fence, nullptr);
            }
            if (slot.pool != VK_NULL_HANDLE) {
                vk.vkDestroyCommandPool(m_device->handle(), slot.pool, nullptr); // frees its buffer
            }
        }
    }
    m_slots.clear();
    m_renderer.reset();
    m_swapchain.reset(); // before the device; the surface stays with the window
    m_device.reset();
    spdlog::info("Viewport render thread stopped");

    std::deque<Job> leftovers;
    {
        const std::lock_guard lock(m_mutex);
        m_finished = true;
        leftovers.swap(m_jobs);
        m_patches.clear(); // nothing left to patch
        m_texturePatches.clear();
        m_paintJobs.clear(); // their readbacks report failure
    }
    m_pendingTexturePatches.clear();
    for (const Job& job : leftovers) {
        runJob(job, nullptr);
    }
}

} // namespace cre::app
