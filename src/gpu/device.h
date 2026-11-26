#pragma once

// The RHI's device: a thin layer over a VkDevice.
//
// Device adds what the renderer needs on top of the Vulkan handles: loaded function
// tables, a memory allocator (VMA), buffer and image creation, and blocking uploads
// through a staging buffer. create() wraps a VkDevice someone else made and never
// destroys it; createForSurface() makes its own device, able to present to a window
// surface (ADR-006), and destroys it last.
//
// Threading: use a Device from one thread at a time, the thread that also submits
// frames on its queue (Vulkan requires queue access to be externally synchronised). In
// the app that is the viewport's render thread (app/viewport/render_thread.h).

#include "gpu/resources.h"
#include "gpu/vulkan_functions.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace cumadh::gpu {

// One piece of a partial buffer update (Device::recordRegionCopies).
struct BufferWrite {
    const Buffer* destination = nullptr;
    VkDeviceSize offset = 0;
    std::span<const std::byte> data;
};

struct DeviceCreateInfo {
    PFN_vkGetInstanceProcAddr getInstanceProcAddr = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE; // must support graphics (and so transfer)
    uint32_t queueFamilyIndex = 0;
};

// For createForSurface(): the instance (its loader entry point) and the window surface
// the device must be able to present to.
struct SurfaceDeviceCreateInfo {
    PFN_vkGetInstanceProcAddr getInstanceProcAddr = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
};

class Device {
  public:
    // Fails (nullptr, with `error` set) if the device is below Vulkan 1.3 or a
    // required function or the allocator cannot be set up.
    static std::unique_ptr<Device> create(const DeviceCreateInfo& info, std::string& error);
    // Picks a Vulkan 1.3 GPU (discrete first) with a queue family that can draw and
    // present to `info.surface`, and creates a device on it with VK_KHR_swapchain,
    // dynamic rendering and synchronization2. The Device owns that VkDevice.
    static std::unique_ptr<Device> createForSurface(const SurfaceDeviceCreateInfo& info, std::string& error);
    ~Device();

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    VkDevice handle() const { return m_info.device; }
    VkPhysicalDevice physicalDevice() const { return m_info.physicalDevice; }
    const VkPhysicalDeviceProperties& properties() const { return m_properties; }
    uint32_t queueFamilyIndex() const { return m_info.queueFamilyIndex; }
    VkQueue queue() const { return m_info.queue; }
    VkInstance instance() const { return m_info.instance; }
    // Meaningful bits in the queue's timestamps; 0 if it cannot write timestamps.
    uint32_t timestampValidBits() const { return m_timestampValidBits; }
    const DeviceFunctions& vk() const { return m_vk; }
    const InstanceFunctions& vkInstance() const { return m_vki; }

    // Allocation. On failure (e.g. out of GPU memory) these return an empty object,
    // which tests false, and log why.
    Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, MemoryUsage memory) const;
    Image createImage(const ImageDesc& desc) const;

    // Copies `data` into `destination` at `offset` through the staging buffer, in
    // chunks, and waits for the copy. Uploading a sub-range is how later milestones
    // update only the parts of a mesh a brush touched. The data is visible to vertex
    // input and shaders of every later submission. Returns false on failure.
    bool uploadBuffer(const Buffer& destination, VkDeviceSize offset, std::span<const std::byte> data);

    // Records into `commands` the copies of every write into its buffer (ARCHITECTURE
    // §6, partial updates of dirty BVH nodes), through `staging`: the data is copied
    // into it now (it must be host-visible, mapped, a transfer source, at least as
    // large as the writes together, and not in use by the GPU), then the command
    // buffer gets a barrier that waits for every earlier read by vertex input and
    // shaders on the queue (the destinations may be buffers that frames still in flight
    // read), one vkCmdCopyBuffer per run of consecutive writes to the same buffer (one
    // region per write), and a barrier that makes the copies visible to vertex input
    // and shaders of everything after them. The writes must not overlap. Nothing waits:
    // the render thread records this into the frame that shows the update. False, with
    // nothing recorded, if a write does not fit its buffer or the staging buffer.
    bool recordRegionCopies(VkCommandBuffer commands, const Buffer& staging,
                            std::span<const BufferWrite> writes) const;

    // Fills a whole sampled image (tightly packed texels) and leaves it in
    // SHADER_READ_ONLY_OPTIMAL. The pixels must fit in the staging buffer.
    bool uploadImage(const Image& destination, std::span<const std::byte> texels);
    // Fills every mip level of a sampled image (levels[i] holds level i's tightly packed
    // texels of `texelBytes` each) in chunks of rows through the staging buffer, so an
    // image may be larger than it, and leaves it in SHADER_READ_ONLY_OPTIMAL. Waits.
    bool uploadImageLevels(const Image& destination, uint32_t texelBytes,
                           std::span<const std::span<const std::byte>> levels);

    // Whether shaders may index arrays of sampled images with values that differ between
    // invocations (Vulkan 1.2 shaderSampledImageArrayNonUniformIndexing, enabled by
    // createForSurface when the GPU has it): what UDIM material textures need (ADR-018).
    bool nonUniformTextureIndexing() const { return m_nonUniformTextureIndexing; }

    // Records commands with `record` into a one-off command buffer, submits it and
    // waits for it to finish. Used by the uploads and by readbacks.
    bool submitAndWait(const std::function<void(VkCommandBuffer)>& record);

    // The first depth format the device can render to: D32_SFLOAT, else X8_D24.
    VkFormat depthFormat() const;
    // The highest sample count up to `wanted` usable for colour + depth attachments.
    VkSampleCountFlagBits sampleCountUpTo(VkSampleCountFlagBits wanted) const;

    void waitIdle() const;

    // Bytes of device-local memory this Device has allocated (buffers and images made
    // through it, not Qt's swapchain), as the allocator counts them.
    VkDeviceSize allocatedDeviceLocalBytes() const;
    // Size of the largest device-local memory heap: the GPU's own memory on a discrete
    // GPU, shared system memory on an integrated one (multires memory budget, M2).
    VkDeviceSize largestDeviceLocalHeap() const;

  private:
    friend class Image; // frees its memory through m_allocator
    Device() = default;

    DeviceCreateInfo m_info;
    VkPhysicalDeviceProperties m_properties{};
    uint32_t m_timestampValidBits = 0;
    InstanceFunctions m_vki;
    DeviceFunctions m_vk;
    VmaAllocator m_allocator = nullptr;
    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    VkCommandBuffer m_commandBuffer = VK_NULL_HANDLE;
    VkFence m_fence = VK_NULL_HANDLE;
    Buffer m_staging;
    bool m_ownsDevice = false; // createForSurface(): destroy the VkDevice last
    bool m_nonUniformTextureIndexing = false;
};

} // namespace cumadh::gpu
