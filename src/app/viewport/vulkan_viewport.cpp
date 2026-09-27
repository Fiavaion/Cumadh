#include "app/viewport/vulkan_viewport.h"

#include <QVulkanDeviceFunctions>
#include <QVulkanFunctions>

#include <spdlog/spdlog.h>

#include <cmath>
#include <cstring>

namespace cre::app {
namespace {

bool isSrgb(VkFormat format) {
    return format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB;
}

// An sRGB-encoded 8-bit value to the linear value the GPU must write so that, after the
// swapchain's sRGB encoding, the stored byte is the original one again.
float srgbToLinear(uint8_t value) {
    const float c = value / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

} // namespace

// Records one render pass per frame whose only job is the attachment clear, plus an
// optional copy of the presented image into host-visible memory for the smoke test.
class ClearRenderer final : public QVulkanWindowRenderer {
  public:
    explicit ClearRenderer(VulkanViewport* window) : m_window(window) {}

    void initResources() override {
        m_device = m_window->vulkanInstance()->deviceFunctions(m_window->device());

        const VkPhysicalDeviceProperties* props = m_window->physicalDeviceProperties();
        spdlog::info("Vulkan device: {} (API {}.{}.{})", props->deviceName,
                     VK_API_VERSION_MAJOR(props->apiVersion), VK_API_VERSION_MINOR(props->apiVersion),
                     VK_API_VERSION_PATCH(props->apiVersion));
        if (props->apiVersion < VK_API_VERSION_1_3) {
            spdlog::warn("This GPU driver supports only Vulkan {}.{}; Cré requires 1.3 (PRD D3)",
                         VK_API_VERSION_MAJOR(props->apiVersion), VK_API_VERSION_MINOR(props->apiVersion));
        }
    }

    void initSwapChainResources() override {
        spdlog::info("Viewport swapchain: {}x{}, colour format {}", m_window->swapChainImageSize().width(),
                     m_window->swapChainImageSize().height(), static_cast<int>(m_window->colorFormat()));
    }

    void releaseSwapChainResources() override { destroyReadbackBuffer(); }

    void startNextFrame() override {
        VkCommandBuffer commands = m_window->currentCommandBuffer();
        recordClear(commands);
        if (m_readbackRequested) {
            m_readbackRequested = false;
            recordReadback(commands);
        }
        m_window->frameReady();
        m_window->notifyFramePresented();
    }

    void requestReadback() { m_readbackRequested = true; }
    bool readbackRecorded() const { return m_readbackBuffer != VK_NULL_HANDLE; }

    ReadbackImage takeReadback() {
        ReadbackImage image;
        if (!readbackRecorded()) {
            image.error = QStringLiteral("no readback was recorded");
            return image;
        }
        // The copy was submitted with the frame; wait until the GPU has executed it.
        m_device->vkDeviceWaitIdle(m_window->device());

        void* mapped = nullptr;
        if (m_device->vkMapMemory(m_window->device(), m_readbackMemory, 0, VK_WHOLE_SIZE, 0, &mapped) !=
            VK_SUCCESS) {
            image.error = QStringLiteral("vkMapMemory failed");
            destroyReadbackBuffer();
            return image;
        }

        // Decode by channel order ourselves: which byte is red depends on the format.
        const VkFormat format = m_window->colorFormat();
        int redByte = 0;
        int blueByte = 0;
        if (format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB) {
            redByte = 2;
            blueByte = 0;
        } else if (format == VK_FORMAT_R8G8B8A8_UNORM || format == VK_FORMAT_R8G8B8A8_SRGB) {
            redByte = 0;
            blueByte = 2;
        } else {
            image.error = QStringLiteral("unsupported swapchain format %1").arg(static_cast<int>(format));
        }

        if (image.error.isEmpty()) {
            image.width = m_readbackSize.width();
            image.height = m_readbackSize.height();
            image.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
            const auto* bytes = static_cast<const uint8_t*>(mapped);
            for (std::size_t i = 0; i < image.pixels.size(); ++i) {
                const uint8_t* pixel = bytes + i * 4;
                image.pixels[i] = Rgb8{pixel[redByte], pixel[1], pixel[blueByte]};
            }
        }
        m_device->vkUnmapMemory(m_window->device(), m_readbackMemory);
        destroyReadbackBuffer();
        return image;
    }

  private:
    void recordClear(VkCommandBuffer commands) {
        // With an sRGB swapchain the GPU encodes what we write, so write linear values.
        const bool srgb = isSrgb(m_window->colorFormat());
        const auto channel = [srgb](uint8_t value) { return srgb ? srgbToLinear(value) : value / 255.0f; };

        // The default render pass has a colour and a depth-stencil attachment, plus a
        // multisample colour attachment when MSAA is on; each needs a clear value.
        VkClearValue clearValues[3] = {};
        clearValues[0].color = {{channel(kViewportClearColor.r), channel(kViewportClearColor.g),
                                 channel(kViewportClearColor.b), 1.0f}};
        clearValues[1].depthStencil = {1.0f, 0};
        clearValues[2].color = clearValues[0].color;

        const QSize size = m_window->swapChainImageSize();
        VkRenderPassBeginInfo beginInfo = {};
        beginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        beginInfo.renderPass = m_window->defaultRenderPass();
        beginInfo.framebuffer = m_window->currentFramebuffer();
        beginInfo.renderArea.extent.width = static_cast<uint32_t>(size.width());
        beginInfo.renderArea.extent.height = static_cast<uint32_t>(size.height());
        beginInfo.clearValueCount = m_window->sampleCountFlagBits() > VK_SAMPLE_COUNT_1_BIT ? 3 : 2;
        beginInfo.pClearValues = clearValues;

        m_device->vkCmdBeginRenderPass(commands, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
        m_device->vkCmdEndRenderPass(commands);
    }

    // Copies the swapchain image (left in PRESENT_SRC layout by the default render pass)
    // into a new host-visible buffer. Requires TRANSFER_SRC usage on the swapchain,
    // which QVulkanWindow enables when supportsGrab() is true.
    void recordReadback(VkCommandBuffer commands) {
        destroyReadbackBuffer();
        const VkDevice device = m_window->device();
        m_readbackSize = m_window->swapChainImageSize();
        const VkDeviceSize byteCount =
            static_cast<VkDeviceSize>(m_readbackSize.width()) * m_readbackSize.height() * 4;

        VkBufferCreateInfo bufferInfo = {};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = byteCount;
        bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (m_device->vkCreateBuffer(device, &bufferInfo, nullptr, &m_readbackBuffer) != VK_SUCCESS) {
            spdlog::error("Readback: vkCreateBuffer failed");
            m_readbackBuffer = VK_NULL_HANDLE;
            return;
        }

        VkMemoryRequirements requirements = {};
        m_device->vkGetBufferMemoryRequirements(device, m_readbackBuffer, &requirements);
        const uint32_t memoryType = findHostCoherentMemoryType(requirements.memoryTypeBits);
        VkMemoryAllocateInfo allocInfo = {};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = requirements.size;
        allocInfo.memoryTypeIndex = memoryType;
        if (memoryType == UINT32_MAX ||
            m_device->vkAllocateMemory(device, &allocInfo, nullptr, &m_readbackMemory) != VK_SUCCESS ||
            m_device->vkBindBufferMemory(device, m_readbackBuffer, m_readbackMemory, 0) != VK_SUCCESS) {
            spdlog::error("Readback: no host-visible memory for {} bytes", byteCount);
            destroyReadbackBuffer();
            return;
        }

        const VkImage image = m_window->swapChainImage(m_window->currentSwapChainImageIndex());
        VkImageMemoryBarrier toTransfer = {};
        toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toTransfer.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toTransfer.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.image = image;
        toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        m_device->vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                       &toTransfer);

        VkBufferImageCopy region = {};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {static_cast<uint32_t>(m_readbackSize.width()),
                              static_cast<uint32_t>(m_readbackSize.height()), 1};
        m_device->vkCmdCopyImageToBuffer(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                         m_readbackBuffer, 1, &region);

        // Hand the image back for presentation and make the copy visible to the host.
        VkImageMemoryBarrier toPresent = toTransfer;
        toPresent.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toPresent.dstAccessMask = 0;
        toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkBufferMemoryBarrier toHost = {};
        toHost.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        toHost.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toHost.buffer = m_readbackBuffer;
        toHost.size = VK_WHOLE_SIZE;
        m_device->vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0,
                                       0, nullptr, 1, &toHost, 1, &toPresent);
    }

    // Host-visible and host-coherent, so mapped reads need no explicit invalidation.
    uint32_t findHostCoherentMemoryType(uint32_t allowedTypes) const {
        VkPhysicalDeviceMemoryProperties properties = {};
        m_window->vulkanInstance()->functions()->vkGetPhysicalDeviceMemoryProperties(
            m_window->physicalDevice(), &properties);
        const VkMemoryPropertyFlags wanted =
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            if ((allowedTypes & (1u << i)) != 0 &&
                (properties.memoryTypes[i].propertyFlags & wanted) == wanted) {
                return i;
            }
        }
        return UINT32_MAX;
    }

    void destroyReadbackBuffer() {
        const VkDevice device = m_window->device();
        if (m_readbackBuffer != VK_NULL_HANDLE) {
            m_device->vkDestroyBuffer(device, m_readbackBuffer, nullptr);
            m_readbackBuffer = VK_NULL_HANDLE;
        }
        if (m_readbackMemory != VK_NULL_HANDLE) {
            m_device->vkFreeMemory(device, m_readbackMemory, nullptr);
            m_readbackMemory = VK_NULL_HANDLE;
        }
    }

    VulkanViewport* m_window;
    QVulkanDeviceFunctions* m_device = nullptr;
    bool m_readbackRequested = false;
    VkBuffer m_readbackBuffer = VK_NULL_HANDLE;
    VkDeviceMemory m_readbackMemory = VK_NULL_HANDLE;
    QSize m_readbackSize;
};

VulkanViewport::VulkanViewport() {
    // Prefer UNORM formats; sRGB ones also work (the renderer compensates).
    setPreferredColorFormats({VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM});
}

QVulkanWindowRenderer* VulkanViewport::createRenderer() {
    m_renderer = new ClearRenderer(this);
    return m_renderer;
}

void VulkanViewport::notifyFramePresented() {
    ++m_framesPresented;
    emit framePresented(m_framesPresented);
}

void VulkanViewport::requestReadback() {
    if (m_renderer != nullptr) {
        m_renderer->requestReadback();
    }
}

bool VulkanViewport::readbackRecorded() const {
    return m_renderer != nullptr && m_renderer->readbackRecorded();
}

ReadbackImage VulkanViewport::takeReadback() {
    if (m_renderer == nullptr) {
        ReadbackImage image;
        image.error = QStringLiteral("the viewport has no renderer yet");
        return image;
    }
    return m_renderer->takeReadback();
}

} // namespace cre::app
