#pragma once

// The GPU painter's render-thread half (PRD M4 "8 k paint stroke latency <= 32 ms";
// ARCHITECTURE ADR-023): carries out the GpuWork the paint side builds (paint/gpu_work.h).
//
// Per painted channel (paint::GpuChannel, kept while that object lives) it holds the tile
// pool, the stroke masks and, per UDIM texture shown, the display pyramid (the linear block
// values the mip levels above the blocks are made of: render::BlockPyramid's numbers, on the
// GPU). A job runs in a command buffer of its own, submitted at once on the device's queue,
// so a frame submitted after it sees its paint (the job ends with a barrier before any later
// shader read): uploads and copies, the paint passes (shaders/paint_dab.comp), the composite
// tiles (paint_composite.comp), the display blocks and levels (paint_display.comp,
// paint_pyramid.comp) copied into the LiveTextures' images (ADR-022, made on first use), and
// a readback. A job with a readback is waited for here (bounded) and its GpuReadback
// completed; others are not waited for.
//
// Refusals (the job's readback then reports failure at once): a job that relies on pools
// this engine does not have (not `fresh`: a render thread that started again), pools past
// the budget (reported as a budget failure: GpuReadback::Failure::Budget), no GPU memory, a
// device that stopped answering. After a refusal the channel's later works are refused too
// until a fresh one (the cache reset): they would build on paint the GPU never did.
//
// Render thread only (the device's thread).

#include "gpu/pipeline.h"
#include "gpu/resources.h"
#include "paint/gpu_budget.h"
#include "paint/gpu_work.h"
#include "render/live_texture.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cumadh::gpu {
class Device;
class TimestampQueries;
} // namespace cumadh::gpu

namespace cumadh::render {

// A job as the render thread takes it: the work, and the textures that show it.
struct PaintJob {
    paint::GpuWork work;
    std::map<int, std::shared_ptr<const LiveTexture>> textures; // by UDIM tile; others are not shown
    bool decodeSrgb = false; // a colour channel: 8-bit sRGB samples are decoded for the mips

    PaintJob() = default;
    PaintJob(const PaintJob&) = delete;
    PaintJob& operator=(const PaintJob&) = delete;
    // A job dropped before it ran (no renderer) reports its readback failed.
    ~PaintJob();
};

struct PaintEngineInfo {
    VkDeviceSize poolBytes = 0;   // the most one pool (tiles or masks) of a channel may take
    VkDeviceSize budgetBytes = 0; // all pools, masks and pyramids of all channels together
    // The one account of that memory (paint/gpu_budget.h, M4 review B2): the channels' tile
    // caches reserve their pools in it, the engine its pyramids, so neither plans for room the
    // other would refuse.
    std::shared_ptr<paint::GpuMemoryBudget> ledger;
};

// Smaller limits than the device's, for tests and benchmarks that reproduce a GPU with less
// memory (`cumadh --paint-gpu-budget`). Zero: the device's own.
struct PaintBudgetOverride {
    VkDeviceSize budgetBytes = 0;
    VkDeviceSize poolBytes = 0;
};

class PaintEngine {
  public:
    // Null, with `why`, if the device cannot run the paint shaders (fewer than 8 storage
    // buffers per stage, 256 invocations per workgroup or 16 KB of shared memory).
    static std::unique_ptr<PaintEngine> create(gpu::Device& device, LiveTextureStore& textures,
                                               std::string& why, PaintBudgetOverride budget = {});
    ~PaintEngine();
    PaintEngine(const PaintEngine&) = delete;
    PaintEngine& operator=(const PaintEngine&) = delete;

    const PaintEngineInfo& info() const { return m_info; }

    // Records and submits `job` (see above). False, with `error`, when it was refused or
    // failed; its readback, if any, has then been failed with the same reason.
    bool run(PaintJob& job, std::string& error);

    // GPU milliseconds (timestamps) and dabs of finished jobs, oldest first (benchmark).
    struct Timing {
        double ms = 0.0;
        uint32_t dabs = 0;
    };
    std::vector<Timing> takeTimings();

    // Waits for every job submitted so far.
    void waitIdle();
    // Lets go of the pools of channels that are gone.
    void collect();

  private:
    struct Slot;
    struct Channel;
    struct ImageBuffer {
        std::weak_ptr<const paint::GpuImage> source;
        gpu::Buffer buffer;
    };
    struct Pyramid {
        std::weak_ptr<const LiveTexture> texture;
        uint32_t firstWord = 0; // in the channel's pyramid buffer
        uint32_t blocksPerSide = 0;
    };

    PaintEngine(gpu::Device& device, LiveTextureStore& textures);
    bool init(std::string& why, PaintBudgetOverride budget);
    const gpu::Pipeline* pipeline(int shader, const std::vector<uint32_t>& constants);
    bool waitForSlot(Slot& slot);
    // A slot's job has finished: its timing and readback.
    void finished(Slot& slot);
    // Finishes the slots whose jobs are done, oldest first, stopping at the first that is not.
    void poll();
    bool ensureBuffer(gpu::Buffer& buffer, VkDeviceSize bytes, VkBufferUsageFlags usage,
                      gpu::MemoryUsage memory, Slot& slot, bool keepContents, VkCommandBuffer commands);
    // False with `error` and its kind when the job cannot be recorded.
    bool record(PaintJob& job, Slot& slot, Channel& channel, std::string& error,
                paint::GpuReadback::Failure& kind);

    gpu::Device& m_device;
    LiveTextureStore& m_textures;
    PaintEngineInfo m_info;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    std::map<std::vector<uint32_t>, gpu::Pipeline> m_pipelines; // by shader number and constants
    gpu::Buffer m_tables;                                       // paint/gpu_work.h gpu_layout's tables
    gpu::Buffer m_dummy;                                        // bound where a job has nothing
    std::vector<std::unique_ptr<Slot>> m_slots;
    std::size_t m_nextSlot = 0;
    uint64_t m_submissions = 0;
    std::unique_ptr<gpu::TimestampQueries> m_timer;
    std::map<const paint::GpuChannel*, std::unique_ptr<Channel>> m_channels;
    std::map<const paint::GpuImage*, ImageBuffer> m_images;
    std::vector<Timing> m_timings;
};

} // namespace cumadh::render
