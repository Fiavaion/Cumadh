#pragma once

// Bridges Qt's QVulkanWindow and Cré's renderer: when Qt has created the device it
// wraps it in a gpu::Device and starts a render::Renderer; every frame it hands the
// renderer the current swapchain image. It also implements the pixel readback that
// `cre --smoke` uses.

#include "app/viewport/vulkan_viewport.h"
#include "gpu/device.h"
#include "gpu/timestamps.h"
#include "render/renderer.h"

#include <QSize>
#include <QVulkanWindow>

#include <memory>
#include <vector>

namespace cre::app {

class ViewportRenderer final : public QVulkanWindowRenderer {
  public:
    explicit ViewportRenderer(VulkanViewport* window) : m_window(window) {}

    void initResources() override;
    void initSwapChainResources() override;
    void releaseSwapChainResources() override;
    void releaseResources() override;
    void startNextFrame() override;

    // Uploads the viewport's mesh now. False (with `error`) if it could not.
    bool uploadMesh(QString* error);
    bool running() const { return m_renderer != nullptr; }
    // Null until the renderer has started (or if it failed to).
    gpu::Device* device() const { return m_device.get(); }
    const render::Renderer* renderer() const { return m_renderer.get(); }

    // GPU timestamps around every frame, for the benchmark. A frame's time is read
    // once Qt has waited for its fence, so times arrive a few frames late. Returns
    // false if the GPU cannot time frames.
    bool setFrameTiming(bool on);
    std::vector<double> takeGpuFrameTimes();

    void requestReadback() { m_readbackRequested = true; }
    bool readbackRecorded() const { return static_cast<bool>(m_readbackBuffer); }
    ReadbackImage takeReadback();

  private:
    void recordFallbackClear(VkCommandBuffer commands);
    void recordReadback(VkCommandBuffer commands, VkImage image);

    VulkanViewport* m_window;
    std::unique_ptr<gpu::Device> m_device;
    std::unique_ptr<render::Renderer> m_renderer;
    bool m_readbackRequested = false;
    gpu::Buffer m_readbackBuffer;
    QSize m_readbackSize;
    std::unique_ptr<gpu::TimestampQueries> m_frameTimer;
    std::vector<double> m_gpuFrameTimes; // milliseconds
};

} // namespace cre::app
