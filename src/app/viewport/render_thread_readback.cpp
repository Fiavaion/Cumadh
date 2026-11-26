// RenderThread's frame readback (render_thread.h): the UI thread asks for the next
// frame's pixels, the render thread copies the presented image into a host-visible
// buffer in the frame's command buffer and decodes it once the frame is done. Split
// from render_thread.cpp (M3 review F10).

#include "app/viewport/render_thread.h"

#include "gpu/barrier.h"
#include "gpu/device.h"
#include "gpu/swapchain.h"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>

namespace cumadh::app {

void RenderThread::requestReadback() {
    const std::lock_guard lock(m_mutex);
    m_readbackRequested = true;
    m_readbackReady = false;
    m_readback = FrameReadback{};
}

bool RenderThread::readbackReady() const {
    const std::lock_guard lock(m_mutex);
    return m_readbackReady;
}

FrameReadback RenderThread::takeReadback() {
    const std::lock_guard lock(m_mutex);
    if (!m_readbackReady) {
        FrameReadback none;
        none.error = "no readback was recorded";
        return none;
    }
    m_readbackReady = false;
    return std::exchange(m_readback, FrameReadback{});
}

// The renderer left `image` in TRANSFER_SRC_OPTIMAL. Copy it into a host-visible buffer,
// then hand the image back for presentation.
void RenderThread::recordReadback(VkCommandBuffer commands, VkImage image) {
    m_readbackExtent = m_swapchain->extent();
    const VkDeviceSize byteCount =
        static_cast<VkDeviceSize>(m_readbackExtent.width) * m_readbackExtent.height * 4;
    m_readbackBuffer =
        m_device->createBuffer(byteCount, VK_BUFFER_USAGE_TRANSFER_DST_BIT, gpu::MemoryUsage::Readback);
    const gpu::DeviceFunctions& vk = m_device->vk();
    if (m_readbackBuffer) {
        VkBufferImageCopy region = {};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {m_readbackExtent.width, m_readbackExtent.height, 1};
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

// Called once the frame that carried the copy has finished on the GPU.
void RenderThread::decodeReadback() {
    FrameReadback image;
    // Which byte is red depends on the swapchain format.
    const VkFormat format = m_swapchain->format();
    int redByte = 0;
    int blueByte = 2;
    if (format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB) {
        redByte = 2;
        blueByte = 0;
    }
    if (!m_swapchain->transferSource()) {
        image.error = "the swapchain does not allow copying images back";
    } else if (!m_readbackBuffer) {
        image.error = "no memory for the readback buffer";
    } else if (format != VK_FORMAT_B8G8R8A8_UNORM && format != VK_FORMAT_B8G8R8A8_SRGB &&
               format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R8G8B8A8_SRGB) {
        image.error = "unsupported swapchain format " + std::to_string(static_cast<int>(format));
    } else {
        m_readbackBuffer.invalidate();
        image.width = static_cast<int>(m_readbackExtent.width);
        image.height = static_cast<int>(m_readbackExtent.height);
        image.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
        const std::byte* bytes = m_readbackBuffer.mapped();
        for (std::size_t i = 0; i < image.pixels.size(); ++i) {
            const auto* pixel = reinterpret_cast<const uint8_t*>(bytes + i * 4);
            image.pixels[i] = render::Rgb8{pixel[redByte], pixel[1], pixel[blueByte]};
        }
    }
    m_readbackBuffer = gpu::Buffer{};
    const std::lock_guard lock(m_mutex);
    m_readback = std::move(image);
    m_readbackReady = true;
}

} // namespace cumadh::app
