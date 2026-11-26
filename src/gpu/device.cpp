#include "gpu/device.h"

#include "gpu/barrier.h"

#include <spdlog/spdlog.h>
#include <vk_mem_alloc.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace cumadh::gpu {
namespace {

// Large enough that a 20 M-triangle mesh uploads in a few dozen chunks, small enough
// to be a negligible share of memory on any GPU Cumadh supports.
constexpr VkDeviceSize kStagingBytes = 64ull * 1024 * 1024;

} // namespace

std::unique_ptr<Device> Device::create(const DeviceCreateInfo& info, std::string& error) {
    std::unique_ptr<Device> device(new Device);
    device->m_info = info;

    if (!device->m_vki.load(info.getInstanceProcAddr, info.instance, error)) {
        return nullptr;
    }
    device->m_vki.vkGetPhysicalDeviceProperties(info.physicalDevice, &device->m_properties);
    const uint32_t api = device->m_properties.apiVersion;
    if (api < VK_API_VERSION_1_3) {
        error = "the GPU driver supports Vulkan " + std::to_string(VK_API_VERSION_MAJOR(api)) + "." +
                std::to_string(VK_API_VERSION_MINOR(api)) + "; Cumadh needs 1.3";
        return nullptr;
    }
    if (!device->m_vk.load(device->m_vki.vkGetDeviceProcAddr, info.device, error)) {
        return nullptr;
    }
    uint32_t familyCount = 0;
    device->m_vki.vkGetPhysicalDeviceQueueFamilyProperties(info.physicalDevice, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    device->m_vki.vkGetPhysicalDeviceQueueFamilyProperties(info.physicalDevice, &familyCount,
                                                           families.data());
    if (info.queueFamilyIndex < familyCount) {
        device->m_timestampValidBits = families[info.queueFamilyIndex].timestampValidBits;
    }

    // VMA fetches the functions it needs itself, through these two entry points.
    VmaVulkanFunctions vmaFunctions = {};
    vmaFunctions.vkGetInstanceProcAddr = info.getInstanceProcAddr;
    vmaFunctions.vkGetDeviceProcAddr = device->m_vki.vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo allocatorInfo = {};
    allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
    allocatorInfo.instance = info.instance;
    allocatorInfo.physicalDevice = info.physicalDevice;
    allocatorInfo.device = info.device;
    allocatorInfo.pVulkanFunctions = &vmaFunctions;
    if (vmaCreateAllocator(&allocatorInfo, &device->m_allocator) != VK_SUCCESS) {
        error = "could not create the GPU memory allocator";
        return nullptr;
    }

    // One reusable command buffer and fence for submitAndWait().
    const DeviceFunctions& vk = device->m_vk;
    VkCommandPoolCreateInfo poolInfo = {};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = info.queueFamilyIndex;
    if (vk.vkCreateCommandPool(info.device, &poolInfo, nullptr, &device->m_commandPool) != VK_SUCCESS) {
        error = "could not create the upload command pool";
        return nullptr;
    }
    VkCommandBufferAllocateInfo bufferInfo = {};
    bufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    bufferInfo.commandPool = device->m_commandPool;
    bufferInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    bufferInfo.commandBufferCount = 1;
    VkFenceCreateInfo fenceInfo = {};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (vk.vkAllocateCommandBuffers(info.device, &bufferInfo, &device->m_commandBuffer) != VK_SUCCESS ||
        vk.vkCreateFence(info.device, &fenceInfo, nullptr, &device->m_fence) != VK_SUCCESS) {
        error = "could not create the upload command buffer";
        return nullptr;
    }

    device->m_staging =
        device->createBuffer(kStagingBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, MemoryUsage::Upload);
    if (!device->m_staging) {
        error = "could not allocate the staging buffer";
        return nullptr;
    }
    return device;
}

Device::~Device() {
    m_staging = Buffer{}; // before the allocator goes
    if (m_fence != VK_NULL_HANDLE) {
        m_vk.vkDestroyFence(m_info.device, m_fence, nullptr);
    }
    if (m_commandPool != VK_NULL_HANDLE) {
        m_vk.vkDestroyCommandPool(m_info.device, m_commandPool, nullptr); // frees the command buffer
    }
    if (m_allocator != nullptr) {
        vmaDestroyAllocator(m_allocator);
    }
    if (m_ownsDevice) {
        m_vk.vkDestroyDevice(m_info.device, nullptr);
    }
}

Buffer Device::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, MemoryUsage memory) const {
    VkBufferCreateInfo bufferInfo = {};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = std::max<VkDeviceSize>(size, 4); // zero-sized buffers are invalid
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo = {};
    switch (memory) {
    case MemoryUsage::GpuOnly: allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE; break;
    case MemoryUsage::Upload:
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        allocInfo.flags =
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        break;
    case MemoryUsage::Readback:
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        break;
    }

    Buffer buffer;
    VmaAllocationInfo result = {};
    const VkResult status = vmaCreateBuffer(m_allocator, &bufferInfo, &allocInfo, &buffer.m_buffer,
                                            &buffer.m_allocation, &result);
    if (status != VK_SUCCESS) {
        spdlog::error("GPU buffer of {} bytes could not be allocated (VkResult {})", size,
                      static_cast<int>(status));
        return Buffer{};
    }
    buffer.m_allocator = m_allocator;
    buffer.m_size = size;
    buffer.m_mapped = static_cast<std::byte*>(result.pMappedData);
    return buffer;
}

Image Device::createImage(const ImageDesc& desc) const {
    VkImageCreateInfo imageInfo = {};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.format = desc.format;
    imageInfo.extent = {desc.extent.width, desc.extent.height, 1};
    imageInfo.mipLevels = std::max(1u, desc.mipLevels);
    imageInfo.arrayLayers = 1;
    imageInfo.samples = desc.samples;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = desc.usage;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo allocInfo = {};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    Image image;
    image.m_device = this;
    image.m_desc = desc;
    VkResult status =
        vmaCreateImage(m_allocator, &imageInfo, &allocInfo, &image.m_image, &image.m_allocation, nullptr);
    if (status != VK_SUCCESS) {
        spdlog::error("GPU image {}x{} could not be allocated (VkResult {})", desc.extent.width,
                      desc.extent.height, static_cast<int>(status));
        image.m_image = VK_NULL_HANDLE;
        return Image{};
    }

    VkImageViewCreateInfo viewInfo = {};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = image.m_image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = desc.format;
    viewInfo.subresourceRange = {desc.aspect, 0, std::max(1u, desc.mipLevels), 0, 1};
    status = m_vk.vkCreateImageView(m_info.device, &viewInfo, nullptr, &image.m_view);
    if (status != VK_SUCCESS) {
        spdlog::error("GPU image view could not be created (VkResult {})", static_cast<int>(status));
        return Image{}; // `image` frees the VkImage as it goes out of scope
    }
    return image;
}

bool Device::submitAndWait(const std::function<void(VkCommandBuffer)>& record) {
    VkCommandBufferBeginInfo beginInfo = {};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (m_vk.vkResetCommandBuffer(m_commandBuffer, 0) != VK_SUCCESS ||
        m_vk.vkBeginCommandBuffer(m_commandBuffer, &beginInfo) != VK_SUCCESS) {
        return false;
    }
    record(m_commandBuffer);
    if (m_vk.vkEndCommandBuffer(m_commandBuffer) != VK_SUCCESS) {
        return false;
    }

    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &m_commandBuffer;
    if (m_vk.vkQueueSubmit(m_info.queue, 1, &submitInfo, m_fence) != VK_SUCCESS) {
        return false;
    }
    const VkResult waited =
        m_vk.vkWaitForFences(m_info.device, 1, &m_fence, VK_TRUE, std::numeric_limits<uint64_t>::max());
    m_vk.vkResetFences(m_info.device, 1, &m_fence);
    return waited == VK_SUCCESS;
}

bool Device::uploadBuffer(const Buffer& destination, VkDeviceSize offset, std::span<const std::byte> data) {
    if (!destination || offset + data.size() > destination.size()) {
        spdlog::error("uploadBuffer: {} bytes at offset {} do not fit the destination", data.size(), offset);
        return false;
    }
    VkDeviceSize done = 0;
    while (done < data.size()) {
        const VkDeviceSize chunk = std::min<VkDeviceSize>(m_staging.size(), data.size() - done);
        std::memcpy(m_staging.mapped(), data.data() + done, chunk);
        m_staging.flush();
        const bool ok = submitAndWait([&](VkCommandBuffer commands) {
            const VkBufferCopy region{0, offset + done, chunk};
            m_vk.vkCmdCopyBuffer(commands, m_staging.handle(), destination.handle(), 1, &region);
            // Make the copy visible to everything that may read the buffer later.
            memoryBarrier(m_vk, commands, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
                          VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT |
                              VK_ACCESS_2_SHADER_READ_BIT);
        });
        if (!ok) {
            spdlog::error("uploadBuffer: the copy submission failed");
            return false;
        }
        done += chunk;
    }
    return true;
}

bool Device::recordRegionCopies(VkCommandBuffer commands, const Buffer& staging,
                                std::span<const BufferWrite> writes) const {
    VkDeviceSize total = 0;
    for (const BufferWrite& write : writes) {
        if (write.destination == nullptr || !*write.destination ||
            write.offset + write.data.size() > write.destination->size()) {
            spdlog::error("recordRegionCopies: {} bytes at offset {} do not fit the destination",
                          write.data.size(), write.offset);
            return false;
        }
        total += write.data.size();
    }
    if (writes.empty()) {
        return true;
    }
    if (!staging || staging.mapped() == nullptr || total > staging.size()) {
        spdlog::error("recordRegionCopies: {} bytes do not fit the staging buffer", total);
        return false;
    }
    VkDeviceSize used = 0;
    for (const BufferWrite& write : writes) {
        std::memcpy(staging.mapped() + used, write.data.data(), write.data.size());
        used += write.data.size();
    }
    staging.flush();

    // Frames still in flight may read these buffers: the copies wait for them (a
    // write-after-read hazard needs only the execution dependency).
    memoryBarrier(m_vk, commands, VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
                  VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    std::vector<VkBufferCopy> regions;
    VkDeviceSize source = 0;
    for (std::size_t i = 0; i < writes.size();) {
        regions.clear();
        std::size_t j = i;
        for (; j < writes.size() && writes[j].destination == writes[i].destination; ++j) {
            regions.push_back({source, writes[j].offset, writes[j].data.size()});
            source += writes[j].data.size();
        }
        m_vk.vkCmdCopyBuffer(commands, staging.handle(), writes[i].destination->handle(),
                             static_cast<uint32_t>(regions.size()), regions.data());
        i = j;
    }
    // Make the copies visible to everything that may read the buffers later.
    memoryBarrier(m_vk, commands, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
                  VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT |
                      VK_ACCESS_2_SHADER_READ_BIT);
    return true;
}

bool Device::uploadImage(const Image& destination, std::span<const std::byte> texels) {
    if (!destination || texels.size() > m_staging.size()) {
        spdlog::error("uploadImage: {} bytes do not fit the staging buffer", texels.size());
        return false;
    }
    std::memcpy(m_staging.mapped(), texels.data(), texels.size());
    m_staging.flush();
    const VkImage image = destination.handle();
    const VkExtent2D extent = destination.desc().extent;
    return submitAndWait([&](VkCommandBuffer commands) {
        transitionImage(m_vk, commands,
                        {image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                         VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT});
        VkBufferImageCopy region = {};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {extent.width, extent.height, 1};
        m_vk.vkCmdCopyBufferToImage(commands, m_staging.handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    1, &region);
        transitionImage(m_vk, commands,
                        {image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT,
                         VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                         VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    });
}

bool Device::uploadImageLevels(const Image& destination, uint32_t texelBytes,
                               std::span<const std::span<const std::byte>> levels) {
    if (!destination || levels.size() != destination.desc().mipLevels || texelBytes == 0) {
        spdlog::error("uploadImageLevels: {} levels for an image of {}", levels.size(),
                      destination ? destination.desc().mipLevels : 0);
        return false;
    }
    const VkImage image = destination.handle();
    const uint32_t levelCount = destination.desc().mipLevels;
    const VkExtent2D extent = destination.desc().extent;
    bool ok = submitAndWait([&](VkCommandBuffer commands) {
        ImageTransition toTransfer{image,
                                   VK_IMAGE_ASPECT_COLOR_BIT,
                                   VK_IMAGE_LAYOUT_UNDEFINED,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   VK_PIPELINE_STAGE_2_NONE,
                                   VK_ACCESS_2_NONE,
                                   VK_PIPELINE_STAGE_2_COPY_BIT,
                                   VK_ACCESS_2_TRANSFER_WRITE_BIT};
        toTransfer.levelCount = levelCount;
        transitionImage(m_vk, commands, toTransfer);
    });
    for (uint32_t level = 0; ok && level < levelCount; ++level) {
        const uint32_t width = std::max(1u, extent.width >> level);
        const uint32_t height = std::max(1u, extent.height >> level);
        const VkDeviceSize rowBytes = VkDeviceSize{width} * texelBytes;
        if (levels[level].size() != rowBytes * height || rowBytes > m_staging.size()) {
            spdlog::error("uploadImageLevels: level {} has {} bytes, not {}", level, levels[level].size(),
                          rowBytes * height);
            return false;
        }
        const uint32_t rowsPerChunk =
            static_cast<uint32_t>(std::min<VkDeviceSize>(height, m_staging.size() / rowBytes));
        for (uint32_t row = 0; ok && row < height; row += rowsPerChunk) {
            const uint32_t rows = std::min(rowsPerChunk, height - row);
            std::memcpy(m_staging.mapped(), levels[level].data() + row * rowBytes, rows * rowBytes);
            m_staging.flush();
            ok = submitAndWait([&](VkCommandBuffer commands) {
                VkBufferImageCopy region = {};
                region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
                region.imageOffset = {0, static_cast<int32_t>(row), 0};
                region.imageExtent = {width, rows, 1};
                m_vk.vkCmdCopyBufferToImage(commands, m_staging.handle(), image,
                                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            });
        }
    }
    if (!ok) {
        spdlog::error("uploadImageLevels: a copy submission failed");
        return false;
    }
    return submitAndWait([&](VkCommandBuffer commands) {
        ImageTransition toShader{image,
                                 VK_IMAGE_ASPECT_COLOR_BIT,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_COPY_BIT,
                                 VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                 VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
                                     VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                 VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
        toShader.levelCount = levelCount;
        transitionImage(m_vk, commands, toShader);
    });
}

VkFormat Device::depthFormat() const {
    for (const VkFormat format : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_X8_D24_UNORM_PACK32}) {
        VkFormatProperties properties = {};
        m_vki.vkGetPhysicalDeviceFormatProperties(m_info.physicalDevice, format, &properties);
        if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0) {
            return format;
        }
    }
    return VK_FORMAT_D16_UNORM; // always supported (Vulkan spec, "Required Format Support")
}

VkSampleCountFlagBits Device::sampleCountUpTo(VkSampleCountFlagBits wanted) const {
    const VkSampleCountFlags supported =
        m_properties.limits.framebufferColorSampleCounts & m_properties.limits.framebufferDepthSampleCounts;
    for (VkSampleCountFlags count = wanted; count > VK_SAMPLE_COUNT_1_BIT; count >>= 1) {
        if ((supported & count) != 0) {
            return static_cast<VkSampleCountFlagBits>(count);
        }
    }
    return VK_SAMPLE_COUNT_1_BIT;
}

void Device::waitIdle() const { m_vk.vkDeviceWaitIdle(m_info.device); }

// ---- Buffer -------------------------------------------------------------------

Buffer::Buffer(Buffer&& other) noexcept { *this = std::move(other); }

Buffer& Buffer::operator=(Buffer&& other) noexcept {
    if (this != &other) {
        destroy();
        m_allocator = std::exchange(other.m_allocator, nullptr);
        m_allocation = std::exchange(other.m_allocation, nullptr);
        m_buffer = std::exchange(other.m_buffer, VK_NULL_HANDLE);
        m_size = std::exchange(other.m_size, 0);
        m_mapped = std::exchange(other.m_mapped, nullptr);
    }
    return *this;
}

Buffer::~Buffer() { destroy(); }

void Buffer::destroy() {
    if (m_buffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(m_allocator, m_buffer, m_allocation);
        m_buffer = VK_NULL_HANDLE;
        m_allocation = nullptr;
        m_mapped = nullptr;
    }
}

void Buffer::flush() const { vmaFlushAllocation(m_allocator, m_allocation, 0, VK_WHOLE_SIZE); }
void Buffer::invalidate() const { vmaInvalidateAllocation(m_allocator, m_allocation, 0, VK_WHOLE_SIZE); }

// ---- Image --------------------------------------------------------------------

Image::Image(Image&& other) noexcept { *this = std::move(other); }

Image& Image::operator=(Image&& other) noexcept {
    if (this != &other) {
        destroy();
        m_device = std::exchange(other.m_device, nullptr);
        m_allocation = std::exchange(other.m_allocation, nullptr);
        m_image = std::exchange(other.m_image, VK_NULL_HANDLE);
        m_view = std::exchange(other.m_view, VK_NULL_HANDLE);
        m_desc = other.m_desc;
    }
    return *this;
}

Image::~Image() { destroy(); }

void Image::destroy() {
    if (m_view != VK_NULL_HANDLE) {
        m_device->vk().vkDestroyImageView(m_device->handle(), m_view, nullptr);
        m_view = VK_NULL_HANDLE;
    }
    if (m_image != VK_NULL_HANDLE) {
        vmaDestroyImage(m_device->m_allocator, m_image, m_allocation);
        m_image = VK_NULL_HANDLE;
        m_allocation = nullptr;
    }
}

VkDeviceSize Device::allocatedDeviceLocalBytes() const {
    const VkPhysicalDeviceMemoryProperties* memory = nullptr;
    vmaGetMemoryProperties(m_allocator, &memory);
    std::vector<VmaBudget> budgets(memory->memoryHeapCount);
    vmaGetHeapBudgets(m_allocator, budgets.data());
    VkDeviceSize bytes = 0;
    for (uint32_t heap = 0; heap < memory->memoryHeapCount; ++heap) {
        if (memory->memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            bytes += budgets[heap].statistics.allocationBytes;
        }
    }
    return bytes;
}

VkDeviceSize Device::largestDeviceLocalHeap() const {
    const VkPhysicalDeviceMemoryProperties* memory = nullptr;
    vmaGetMemoryProperties(m_allocator, &memory);
    VkDeviceSize largest = 0;
    for (uint32_t heap = 0; heap < memory->memoryHeapCount; ++heap) {
        if (memory->memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            largest = std::max(largest, memory->memoryHeaps[heap].size);
        }
    }
    return largest;
}

} // namespace cumadh::gpu
