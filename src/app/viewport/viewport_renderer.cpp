#include "app/viewport/viewport_renderer.h"

#include "core/mesh/mesh.h"
#include "gpu/barrier.h"

#include <QCoreApplication>
#include <QVulkanDeviceFunctions>
#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <optional>
#include <string>
#include <utility>

namespace cre::app {

void ViewportRenderer::initResources() {
    QVulkanInstance* instance = m_window->vulkanInstance();
    gpu::DeviceCreateInfo info;
    info.getInstanceProcAddr =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(instance->getInstanceProcAddr("vkGetInstanceProcAddr"));
    info.instance = instance->vkInstance();
    info.physicalDevice = m_window->physicalDevice();
    info.device = m_window->device();
    info.queue = m_window->graphicsQueue();
    info.queueFamilyIndex = m_window->graphicsQueueFamilyIndex();

    const VkPhysicalDeviceProperties* props = m_window->physicalDeviceProperties();
    spdlog::info("Vulkan device: {} (API {}.{}.{})", props->deviceName,
                 VK_API_VERSION_MAJOR(props->apiVersion), VK_API_VERSION_MINOR(props->apiVersion),
                 VK_API_VERSION_PATCH(props->apiVersion));

    std::string error;
    m_device = gpu::Device::create(info, error);
    if (m_device) {
        m_renderer = render::Renderer::create(*m_device, m_window->colorFormat(), error);
    }
    if (!m_renderer) {
        spdlog::error("The renderer could not start: {}", error);
        m_device.reset();
        m_window->reportRenderError(
            QCoreApplication::translate("cre::app::VulkanViewport", "The 3D viewport could not start: %1")
                .arg(QString::fromStdString(error)));
        return;
    }

    QString uploadError;
    if (!uploadMesh(&uploadError)) {
        m_window->reportRenderError(uploadError);
    }
}

void ViewportRenderer::initSwapChainResources() {
    const QSize size = m_window->swapChainImageSize();
    spdlog::info("Viewport swapchain: {}x{}, colour format {}", size.width(), size.height(),
                 static_cast<int>(m_window->colorFormat()));
    if (m_renderer &&
        !m_renderer->resize({static_cast<uint32_t>(size.width()), static_cast<uint32_t>(size.height())})) {
        spdlog::error("The viewport's render targets could not be allocated");
        m_renderer.reset();
        m_device.reset();
        m_window->reportRenderError(QCoreApplication::translate(
            "cre::app::VulkanViewport", "The 3D viewport ran out of GPU memory for its render targets."));
    }
}

void ViewportRenderer::releaseSwapChainResources() {
    m_readbackBuffer = gpu::Buffer{};
    if (m_renderer) {
        m_renderer->releaseTargets();
    }
}

void ViewportRenderer::releaseResources() {
    m_readbackBuffer = gpu::Buffer{};
    m_frameTimer.reset();
    m_renderer.reset(); // before the device it uses
    m_device.reset();
}

bool ViewportRenderer::uploadMesh(QString* error) {
    if (!m_renderer) {
        return true; // uploaded when the renderer starts
    }
    const std::shared_ptr<const Mesh>& mesh = m_window->mesh();
    if (!mesh) {
        m_renderer->clearMesh();
        return true;
    }
    std::string uploadError;
    if (!m_renderer->setMesh(*mesh, uploadError)) {
        if (error != nullptr) {
            *error =
                QCoreApplication::translate("cre::app::VulkanViewport", "The mesh could not be displayed: %1")
                    .arg(QString::fromStdString(uploadError));
        }
        return false;
    }
    return true;
}

void ViewportRenderer::startNextFrame() {
    VkCommandBuffer commands = m_window->currentCommandBuffer();
    const int imageIndex = m_window->currentSwapChainImageIndex();
    const QSize size = m_window->swapChainImageSize();
    if (m_window->takeFramePending()) {
        m_window->frameAll();
    }

    if (m_renderer) {
        const bool readback = m_readbackRequested;
        m_readbackRequested = false;

        render::FrameTarget target;
        target.image = m_window->swapChainImage(imageIndex);
        target.view = m_window->swapChainImageView(imageIndex);
        target.extent = {static_cast<uint32_t>(size.width()), static_cast<uint32_t>(size.height())};
        target.finalLayout =
            readback ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        const uint32_t slot = static_cast<uint32_t>(m_window->currentFrame());
        if (m_frameTimer) {
            // Qt has waited for this slot's previous frame, so its time is ready.
            if (const std::optional<double> ms = m_frameTimer->read(slot)) {
                m_gpuFrameTimes.push_back(*ms);
            }
            m_frameTimer->begin(commands, slot);
        }
        m_renderer->record(commands, target, m_window->camera(), m_window->displayOptions());
        if (m_frameTimer) {
            m_frameTimer->end(commands, slot);
        }
        if (readback) {
            recordReadback(commands, target.image);
        }
    } else {
        recordFallbackClear(commands);
    }
    m_window->frameReady();
    m_window->notifyFramePresented();
}

bool ViewportRenderer::setFrameTiming(bool on) {
    if (m_frameTimer) {
        m_device->waitIdle(); // frames in flight still write to the old query pool
    }
    m_gpuFrameTimes.clear();
    if (!on || !m_device) {
        m_frameTimer.reset();
        return !on;
    }
    std::string error;
    m_frameTimer = gpu::TimestampQueries::create(
        *m_device, static_cast<uint32_t>(QVulkanWindow::MAX_CONCURRENT_FRAME_COUNT), error);
    if (!m_frameTimer) {
        spdlog::warn("Frame timing unavailable: {}", error);
    }
    return m_frameTimer != nullptr;
}

std::vector<double> ViewportRenderer::takeGpuFrameTimes() { return std::exchange(m_gpuFrameTimes, {}); }

// Without a renderer (it failed to start) the frame is still presented, cleared to the
// background through Qt's default render pass, while the app reports the error.
void ViewportRenderer::recordFallbackClear(VkCommandBuffer commands) {
    VkClearValue clearValues[3] = {};
    clearValues[0].color = {{render::kBackgroundColor.r / 255.0f, render::kBackgroundColor.g / 255.0f,
                             render::kBackgroundColor.b / 255.0f, 1.0f}};
    clearValues[1].depthStencil = {1.0f, 0};
    clearValues[2].color = clearValues[0].color;

    const QSize size = m_window->swapChainImageSize();
    VkRenderPassBeginInfo beginInfo = {};
    beginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    beginInfo.renderPass = m_window->defaultRenderPass();
    beginInfo.framebuffer = m_window->currentFramebuffer();
    beginInfo.renderArea.extent = {static_cast<uint32_t>(size.width()), static_cast<uint32_t>(size.height())};
    beginInfo.clearValueCount = m_window->sampleCountFlagBits() > VK_SAMPLE_COUNT_1_BIT ? 3 : 2;
    beginInfo.pClearValues = clearValues;
    QVulkanDeviceFunctions* qt = m_window->vulkanInstance()->deviceFunctions(m_window->device());
    qt->vkCmdBeginRenderPass(commands, &beginInfo, VK_SUBPASS_CONTENTS_INLINE);
    qt->vkCmdEndRenderPass(commands);
}

// The renderer left `image` in TRANSFER_SRC_OPTIMAL. Copy it into a host-visible buffer,
// then hand the image back for presentation. Requires TRANSFER_SRC usage on the
// swapchain, which QVulkanWindow enables when supportsGrab() is true.
void ViewportRenderer::recordReadback(VkCommandBuffer commands, VkImage image) {
    m_readbackSize = m_window->swapChainImageSize();
    const VkDeviceSize byteCount =
        static_cast<VkDeviceSize>(m_readbackSize.width()) * m_readbackSize.height() * 4;
    m_readbackBuffer =
        m_device->createBuffer(byteCount, VK_BUFFER_USAGE_TRANSFER_DST_BIT, gpu::MemoryUsage::Readback);
    const gpu::DeviceFunctions& vk = m_device->vk();
    if (m_readbackBuffer) {
        VkBufferImageCopy region = {};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {static_cast<uint32_t>(m_readbackSize.width()),
                              static_cast<uint32_t>(m_readbackSize.height()), 1};
        vk.vkCmdCopyImageToBuffer(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                  m_readbackBuffer.handle(), 1, &region);
        gpu::memoryBarrier(vk, commands, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                           VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
    }
    gpu::transitionImage(vk, commands,
                         {image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                          VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_NONE,
                          VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE});
}

ReadbackImage ViewportRenderer::takeReadback() {
    ReadbackImage image;
    if (!m_readbackBuffer) {
        image.error = QStringLiteral("no readback was recorded");
        return image;
    }
    m_device->waitIdle(); // the copy was submitted with the frame; wait for it
    m_readbackBuffer.invalidate();

    // Decode by channel order ourselves: which byte is red depends on the format.
    const VkFormat format = m_window->colorFormat();
    int redByte = 0;
    int blueByte = 2;
    if (format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB) {
        redByte = 2;
        blueByte = 0;
    } else if (format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R8G8B8A8_SRGB) {
        image.error = QStringLiteral("unsupported swapchain format %1").arg(static_cast<int>(format));
        m_readbackBuffer = gpu::Buffer{};
        return image;
    }

    image.width = m_readbackSize.width();
    image.height = m_readbackSize.height();
    image.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
    const std::byte* bytes = m_readbackBuffer.mapped();
    for (std::size_t i = 0; i < image.pixels.size(); ++i) {
        const auto* pixel = reinterpret_cast<const uint8_t*>(bytes + i * 4);
        image.pixels[i] = render::Rgb8{pixel[redByte], pixel[1], pixel[blueByte]};
    }
    m_readbackBuffer = gpu::Buffer{};
    return image;
}

} // namespace cre::app
