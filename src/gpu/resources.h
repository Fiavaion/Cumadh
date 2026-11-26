#pragma once

// GPU buffers and images. Both own their memory (allocated through the Vulkan Memory
// Allocator, VMA) and free it when destroyed. They are move-only: exactly one owner.

#include <vulkan/vulkan.h>

#include <cstddef>

// VMA's handle types, declared here so this header does not pull in all of VMA.
typedef struct VmaAllocator_T* VmaAllocator;
typedef struct VmaAllocation_T* VmaAllocation;

namespace cumadh::gpu {

class Device;

// Where a buffer's memory lives, which decides who can touch it.
enum class MemoryUsage {
    GpuOnly,  // device-local; filled by Device::uploadBuffer (vertex/index data, images)
    Upload,   // host-visible and mapped; the CPU writes it sequentially (staging)
    Readback, // host-visible and mapped; the CPU reads it after the GPU wrote it
};

class Buffer {
  public:
    Buffer() = default;
    Buffer(Buffer&& other) noexcept;
    Buffer& operator=(Buffer&& other) noexcept;
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    ~Buffer();

    explicit operator bool() const { return m_buffer != VK_NULL_HANDLE; }
    VkBuffer handle() const { return m_buffer; }
    VkDeviceSize size() const { return m_size; }

    // Host-visible buffers only (Upload, Readback): the persistently mapped pointer.
    std::byte* mapped() const { return m_mapped; }
    // Makes CPU writes visible to the GPU (Upload) before a submit that reads them.
    void flush() const;
    // Makes GPU writes visible to the CPU (Readback) after the GPU work has finished.
    void invalidate() const;

  private:
    friend class Device;
    void destroy();

    VmaAllocator m_allocator = nullptr;
    VmaAllocation m_allocation = nullptr;
    VkBuffer m_buffer = VK_NULL_HANDLE;
    VkDeviceSize m_size = 0;
    std::byte* m_mapped = nullptr;
};

struct ImageDesc {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    VkImageUsageFlags usage = 0;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    uint32_t mipLevels = 1; // level i is max(1, extent >> i)
};

// A 2D image with one layer and `desc.mipLevels` mip levels, plus a view of all of them.
class Image {
  public:
    Image() = default;
    Image(Image&& other) noexcept;
    Image& operator=(Image&& other) noexcept;
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;
    ~Image();

    explicit operator bool() const { return m_image != VK_NULL_HANDLE; }
    VkImage handle() const { return m_image; }
    VkImageView view() const { return m_view; }
    const ImageDesc& desc() const { return m_desc; }

  private:
    friend class Device;
    void destroy();

    const Device* m_device = nullptr;
    VmaAllocation m_allocation = nullptr;
    VkImage m_image = VK_NULL_HANDLE;
    VkImageView m_view = VK_NULL_HANDLE;
    ImageDesc m_desc;
};

} // namespace cumadh::gpu
