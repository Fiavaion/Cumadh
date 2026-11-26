#pragma once

// PaintEngine's private parts, shared by paint_engine.cpp (set-up, submission) and
// paint_engine_record.cpp (recording a job). Not for other files.

#include "render/paint_engine.h"

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cumadh::render {

inline constexpr int kShaderPaint = 0;
inline constexpr int kShaderComposite = 1;
inline constexpr int kShaderDisplay = 2;
inline constexpr int kShaderPyramid = 3;

// One job in flight: its command buffer, fence and buffers (kSlots of them take turns).
struct PaintEngine::Slot {
    uint32_t index = 0;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE; // signalled when the slot's last job has finished
    VkDescriptorPool descriptors = VK_NULL_HANDLE;
    gpu::Buffer jobBuffer;            // the tables, then the job's words (device-local)
    gpu::Buffer staging;              // what the CPU hands over (host-visible)
    gpu::Buffer scratch;              // display texels on their way into the images
    gpu::Buffer readback;             // slots read back (host-visible)
    std::vector<gpu::Buffer> garbage; // replaced buffers, freed once the fence has signalled
    bool timed = false;
    uint32_t dabs = 0;
    uint64_t submission = 0;                     // when its job was submitted
    std::shared_ptr<paint::GpuReadback> pending; // its job's readback, completed when it finishes
    std::size_t pendingBytes = 0;
};

// A channel's buffers on the GPU.
struct PaintEngine::Channel {
    Channel() = default;
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    ~Channel() {
        if (ledger) {
            ledger->release(pyramidReserved);
        }
    }

    std::weak_ptr<const paint::GpuChannel> source;
    paint::TextureFormat format;
    std::size_t tileBytes = 0;
    gpu::Buffer pool;  // reserved in the ledger by the channel's tile cache
    gpu::Buffer masks; // likewise
    gpu::Buffer pyramid;
    uint32_t pyramidWords = 0; // in use
    std::map<const LiveTexture*, Pyramid> pyramids;
    std::shared_ptr<paint::GpuMemoryBudget> ledger;
    uint64_t pyramidReserved = 0; // bytes of the pyramid buffer reserved in the ledger
    // A job of this channel was refused: later works build on paint the GPU never did and are
    // refused the same way until a fresh one.
    bool refused = false;
    std::string refusedWhy;
    paint::GpuReadback::Failure refusedKind = paint::GpuReadback::Failure::Lost;
};

} // namespace cumadh::render
