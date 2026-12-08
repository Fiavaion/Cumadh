#pragma once

// The viewport's render thread (ARCHITECTURE §7, ADR-006).
//
// Ownership: once started, this thread is the only one that calls Vulkan for the
// viewport. It creates the device on the window's surface, owns the swapchain, the
// command buffers, the renderer and every per-frame object, records and submits
// frames, presents them and tears it all down in order when it stops. Pacing (ADR-032,
// frame_pacer.h): MAILBOX presentation where offered, the thread then starting at most two
// frames per display refresh; FIFO otherwise, where present paces the frames. While pen
// input arrives one frame is in flight, else two; the newest patches, camera and cursor
// are taken right before a frame is recorded. The UI thread only hands it state:
//   - setState(): the camera, display options, drawable size and visibility, copied
//     under a lock; the latest state wins and a frame is drawn if one was asked for;
//   - post() / call(): jobs that run on this thread between frames with the device and
//     renderer. Mesh uploads (one buffer set per scene object) go through here;
//   - postVertexPatch(): partial updates of an object's vertex buffers (the dirty BVH
//     leaves of a sculpted level, core/bvh/vertex_patch.h; ARCHITECTURE §3
//     "GpuUploader"). Patches are data, copied from the mesh by its writer, so this
//     thread never reads a mesh being sculpted. The patches queued since the last frame
//     are merged per object (the newest data per leaf) and their copies recorded at
//     the start of the next frame's own command buffer, through that frame slot's
//     staging buffer (gpu::Device::recordRegionCopies): nothing waits for the frames
//     still in flight, the GPU orders the copies after their reads.
//   - postTexturePatch(): regions of a paint channel's textures (render/live_texture.h,
//     ADR-019), recorded into the next frame the same way, after the vertex patches. A
//     patch whose texture no material uses yet waits for one (the paint side makes the
//     channel's material before or right after its first patch); one whose texture is
//     gone is dropped.
// Results come back through Callbacks, invoked on this thread; the viewport forwards
// them to the UI thread as queued calls. Nothing here ever waits for the UI thread, so
// the UI thread may wait for this one (call(), stop()) without deadlock.
//
// Those waits are bounded (ADR-006 "Bounded waits"): a driver that never returns from
// a fence wait or a present must not hang the UI. call() gives up on a job that has not
// started by the deadline; stop() detaches a thread that has not finished by then, and
// the owner must then leak this object, since the thread still uses it.
//
// Qt-free: the window system layer supplies the Vulkan instance and surface, and must
// keep the surface alive until the RenderThread is destroyed.

#include "app/viewport/frame_pacer.h"
#include "core/scene/camera.h"
#include "gpu/resources.h"
#include "gpu/swapchain.h"
#include "platform/timer_resolution.h"
#include "render/paint_engine.h"
#include "render/renderer.h"

#include <vulkan/vulkan.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace cumadh {
struct Mesh;
class LevelBvh;
struct VertexPatch;
} // namespace cumadh

namespace cumadh::gpu {
class Device;
class Swapchain;
class TimestampQueries;
} // namespace cumadh::gpu

namespace cumadh::app {

// What a job gets: the render thread's device and renderer.
struct RenderContext {
    gpu::Device& device;
    render::Renderer& renderer;
};

// What the UI thread hands over for the next frame.
struct FrameState {
    Camera camera;
    render::DisplayOptions options;
    VkExtent2D pixelSize{};         // drawable size in physical pixels
    bool exposed = false;           // false while hidden or minimised: nothing is drawn
    double refreshHz = 0.0;         // the window's screen, for pacing (ADR-032); 0: unknown
    std::vector<bool> visible;      // per uploaded mesh (scene object); missing entries are shown
    render::BrushCursor cursor;     // in physical pixels
    render::StencilOverlay stencil; // MUDBOX_PARITY §5, in physical pixels
    // The lit mode's environment and per-object materials (render/pbr_pass.h, ADR-018):
    // shared, so a frame state is cheap to copy; uploaded when a pointer changes.
    std::shared_ptr<const render::EnvironmentMaps> environment;
    std::vector<std::shared_ptr<const render::MaterialBinding>> materials;
    // The guide curves' overlay (render::Renderer::setGuideLines; ADR-026): shared, uploaded
    // when the pointer changes.
    std::shared_ptr<const std::vector<Vec3>> guideLines;
};

// A mesh to upload and the BVH whose slot order its buffers take (render::MeshSource);
// the shared pointers keep both alive for the upload job.
struct MeshUpload {
    std::shared_ptr<const Mesh> mesh;
    std::shared_ptr<const LevelBvh> order;
};

// Facts about the device, reported once it is running.
struct RenderInfo {
    VkPhysicalDeviceProperties properties{};
    VkFormat colorFormat = VK_FORMAT_UNDEFINED;
    bool readbackSupported = false;
    VkDeviceSize deviceLocalBytes = 0; // the largest device-local heap (gpu::Device)
    // GPU painting (ADR-023): whether the device runs the paint shaders (else `paintWhy`
    // says why not) and the paint pools' budget (render::PaintEngineInfo).
    bool gpuPainting = false;
    std::string paintWhy;
    render::PaintEngineInfo paintBudget;
    // The present mode the swapchain got (gpu::presentModeName) and whether it paces the
    // frames (FIFO) or the thread paces itself (ADR-032).
    std::string presentMode;
    bool presentPaces = true;
};

// Where the render thread's time went in one frame that showed a pen-made patch
// (benchmark), milliseconds.
struct FrameStages {
    double intervalMs = 0.0;  // since the previous frame started
    double fenceWaitMs = 0.0; // waiting for earlier frames to finish
    double acquireMs = 0.0;   // waiting for a swapchain image
    double presentMs = 0.0;   // in vkQueuePresentKHR
    uint32_t framesInFlight = 0;
};

// A presented frame copied back to the CPU, decoded to RGB.
struct FrameReadback {
    int width = 0;
    int height = 0;
    std::vector<render::Rgb8> pixels; // row-major, top row first
    std::string error;                // set instead of pixels if the readback failed
};

enum class RenderFailure {
    Start,  // no device or renderer: the viewport cannot draw
    Upload, // the initial meshes could not be uploaded; rendering continues without them
    Memory, // no GPU memory for the render targets; rendering stopped
    Lost,   // the device or the window surface was lost; rendering stopped
};

class RenderThread {
  public:
    struct Setup {
        PFN_vkGetInstanceProcAddr getInstanceProcAddr = nullptr;
        VkInstance instance = VK_NULL_HANDLE;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        std::vector<MeshUpload> meshes; // uploaded once the renderer is running
        // Held while `meshes` are read: another thread may be writing them (the mesh
        // lock, ADR-011). May be null.
        std::shared_ptr<std::timed_mutex> meshLock;
        FrameState state;
        render::PaintBudgetOverride paintBudget; // smaller paint limits (tests, benchmarks)
        gpu::PresentPreference presentPreference = gpu::PresentPreference::Auto; // ADR-032
    };
    struct Callbacks {
        std::function<void(const RenderInfo&)> started;
        std::function<void()> framePresented; // after the frame is queued for presentation
        std::function<void(RenderFailure, const std::string&)> failed;
    };
    using Job = std::function<void(RenderContext*)>; // null context: no renderer

    // How long the UI thread waits for this thread by default: far longer than any
    // frame or small upload, short enough that a hung driver does not look like a
    // hung application for long.
    static constexpr std::chrono::milliseconds kDefaultWait{10'000};

    RenderThread(Setup setup, Callbacks callbacks);
    // Stops the thread and joins it, however long that takes. Call stop() first to
    // bound the wait.
    ~RenderThread();

    RenderThread(const RenderThread&) = delete;
    RenderThread& operator=(const RenderThread&) = delete;

    // Replaces the state for the next frame and, if `drawFrame`, asks for one.
    void setState(const FrameState& state, bool drawFrame);

    // Runs `job` on the render thread before the next frame. If the thread has no
    // renderer (it failed or stopped), the job runs at once, here, with nullptr.
    void post(Job job);
    // post() and wait for the job to finish; an exception from the job is rethrown
    // here. If the job has not started within `timeout` (the thread is stuck in the
    // driver), it is cancelled, an error is logged and this returns false. A job that
    // has started is waited for to the end, since it may use the caller's variables.
    bool call(const Job& job, std::chrono::milliseconds timeout = kDefaultWait);

    // Queues a partial update of object `object`'s vertex buffers and asks for a frame
    // to show it (see above). A patch in another vertex order than the object's buffers
    // (made before a level switch) is dropped. Any thread may call this (the stroke
    // worker does). `sourceNs`: the steady-clock time (ns) of the earliest pen sample
    // behind the patch, or 0; the batch it lands in then reports its latency.
    void postVertexPatch(std::size_t object, std::shared_ptr<const VertexPatch> patch, uint64_t sourceNs = 0);
    // Queues regions of a paint texture (see above) and asks for a frame to show them. Any
    // thread may call this (the stroke worker and the level worker do); `sourceNs` as for
    // postVertexPatch: the frame that shows the patch reports its latency with them.
    void postTexturePatch(std::shared_ptr<const render::TexturePatch> patch, uint64_t sourceNs = 0);
    // Queues a GPU paint job (render/paint_engine.h, ADR-023): it runs on this thread before
    // the next frame, in a submission of its own, and asks for a frame to show it. Any
    // thread may call this (the stroke worker and the level worker do); a job that cannot
    // run (no renderer, no paint engine) is dropped, which fails its readback. `sourceNs`
    // as for postVertexPatch.
    void postPaintJob(std::shared_ptr<render::PaintJob> job, uint64_t sourceNs = 0);
    // GPU milliseconds and dabs of the paint jobs run so far (benchmark), oldest first.
    std::vector<render::PaintEngine::Timing> takePaintGpuTimes();
    // Paint jobs the engine refused (or that had no engine) since the thread started.
    uint64_t paintJobsRefused() const { return m_paintJobsRefused.load(); }
    // Milliseconds each batch of patches took to merge and record into its frame
    // (benchmark), oldest first.
    std::vector<double> takePatchUploadTimes();
    // Per batch with a known source time: milliseconds from the earliest pen sample
    // behind it to the submission of the frame that copies it to the GPU and shows it
    // (PRD §5 brush latency), oldest first.
    std::vector<double> takePatchLatencies();
    // Per batch: milliseconds its oldest patch waited on this thread, from
    // postVertexPatch to the frame's submission (benchmark), oldest first.
    std::vector<double> takePatchQueueTimes();
    // Per patch with a known source time: milliseconds from its earliest pen sample to
    // postVertexPatch, i.e. the stroke worker's part (benchmark), oldest first.
    std::vector<double> takePatchComputeTimes();
    // Per batch with a known source time: the stages of the frame that showed it
    // (benchmark), oldest first.
    std::vector<FrameStages> takeFrameStages();

    // Asks the thread to stop and waits up to `timeout` for it. True: it has been
    // joined, the GPU is idle and every Vulkan object the thread made, the device
    // included, is destroyed. False: it is still running (stuck in the driver); it has
    // been detached and its callbacks will no longer be called, and this object must
    // never be destroyed, because the thread still uses it (ADR-006).
    bool stop(std::chrono::milliseconds timeout = kDefaultWait);

    // Copies the next presented frame back to the CPU. readbackReady() turns true
    // before the framePresented callback of that frame.
    void requestReadback();
    bool readbackReady() const;
    FrameReadback takeReadback();

    // GPU timestamps around every frame (benchmark). False if the GPU cannot time them.
    bool setFrameTiming(bool on);
    std::vector<double> takeGpuFrameTimes(); // milliseconds, oldest first

  private:
    struct FrameSlot {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;          // signalled when the slot's last frame has finished
        gpu::Buffer staging;                     // the vertex patches its frame copies (recordPatches)
        gpu::Buffer textureStaging;              // the texture patches (recordTexturePatches)
        VkSemaphore imageReady = VK_NULL_HANDLE; // signalled when the acquired image may be written
        bool timed = false;                      // its last frame wrote GPU timestamps
    };
    enum class FrameResult { Presented, Retry, Skipped, Stop };

    void run();
    void loop(); // start() and the frame loop, until a stop; run() catches what they throw
    bool start();
    bool stopRequested() const;
    // Calls one of m_callbacks unless stop() has given up on this thread.
    template <typename Report>
    void report(const Report& callback);
    FrameResult drawFrame(const FrameState& state, bool readback);
    bool ensureSwapchain(const FrameState& state, bool& zeroSize);
    void recordReadback(VkCommandBuffer commands, VkImage image);
    struct QueuedPatch {
        std::size_t object = 0;
        std::shared_ptr<const VertexPatch> patch;
        uint64_t sourceNs = 0;
        uint64_t postedNs = 0; // when postVertexPatch queued it
    };
    using PatchQueue = std::vector<QueuedPatch>;
    struct QueuedTexturePatch {
        std::shared_ptr<const render::TexturePatch> patch;
        uint64_t sourceNs = 0;
        uint64_t postedNs = 0;
    };
    // Records the pending patches' copies at the start of `slot`'s command buffer.
    // Returns the earliest source time among them (0 if none is known).
    uint64_t recordPatches(FrameSlot& slot, uint64_t& earliestPosted);
    // The same for the pending texture patches whose textures are on the GPU, after the
    // frame's materials are set (render_thread_textures.cpp); the others keep waiting.
    uint64_t recordTexturePatches(FrameSlot& slot, uint64_t& earliestPosted);
    struct QueuedPaintJob {
        std::shared_ptr<render::PaintJob> job;
        uint64_t sourceNs = 0;
        uint64_t postedNs = 0;
    };
    // Runs queued paint jobs (render_thread_paint.cpp); the next frame reports their latency.
    void runPaintJobs(std::vector<QueuedPaintJob>& jobs);
    void decodeReadback();
    void shutDown();
    // Benchmark records (take*()) are kept until a benchmark takes them; a session that never
    // does stops adding at kMaxRecords (TD-068).
    static constexpr std::size_t kMaxRecords = 100'000;
    template <typename T>
    static void record(std::vector<T>& records, const T& value) {
        if (records.size() < kMaxRecords) {
            records.push_back(value);
        }
    }

    Setup m_setup;
    Callbacks m_callbacks;
    std::mutex m_callbackMutex; // held while a callback runs; guards m_callbacksArmed
    bool m_callbacksArmed = true;

    // Shared with the UI thread, under m_mutex.
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    FrameState m_state;
    bool m_frameRequested = false;
    bool m_readbackRequested = false;
    bool m_stopRequested = false;
    bool m_finished = false; // the thread no longer runs jobs
    bool m_exited = false;   // run() has returned from everything it does
    std::condition_variable m_exit;
    std::deque<Job> m_jobs;
    PatchQueue m_patches; // oldest first
    std::vector<double> m_patchUploadMs;
    std::vector<double> m_patchLatencyMs;
    std::vector<double> m_patchQueueMs;
    std::vector<double> m_patchComputeMs;             // under m_mutex
    std::atomic<uint64_t> m_strokeInputNs{0};         // the newest pen-made patch or paint job's arrival
    std::vector<QueuedTexturePatch> m_texturePatches; // under m_mutex, oldest first
    std::vector<QueuedPaintJob> m_paintJobs;          // under m_mutex, oldest first
    PatchQueue m_pendingPatches;                      // render thread only: waiting for the next frame
    std::vector<QueuedTexturePatch> m_pendingTexturePatches; // render thread only
    FrameReadback m_readback;
    bool m_readbackReady = false;

    // Render thread only.
    std::unique_ptr<gpu::Device> m_device;
    std::unique_ptr<gpu::Swapchain> m_swapchain;
    std::unique_ptr<render::Renderer> m_renderer;
    std::unique_ptr<render::PaintEngine> m_paintEngine; // null: the device cannot paint
    std::atomic<uint64_t> m_paintJobsRefused{0};
    uint64_t m_paintSourceNs = 0; // the earliest pen sample behind paint jobs run since the last frame
    uint64_t m_paintPostedNs = 0;
    std::unique_ptr<gpu::TimestampQueries> m_frameTimer;
    std::vector<FrameSlot> m_slots;
    uint64_t m_frameNumber = 0;
    VkExtent2D m_requestedSize{}; // the UI size the swapchain was last built for
    bool m_swapchainDirty = true;
    std::vector<double> m_gpuFrameTimes;
    FramePacer m_pacer;
    platform::TimerResolutionRequest m_timerResolution; // held while self-paced frames are due
    uint64_t m_lastFrameStartNs = 0;
    std::vector<FrameStages> m_frameStages;
    gpu::Buffer m_readbackBuffer; // the copy of the frame that carried a readback
    VkExtent2D m_readbackExtent{};

    std::thread m_thread; // last: starts after every member above exists
};

} // namespace cumadh::app
