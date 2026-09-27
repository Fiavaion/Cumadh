#pragma once

// Bridges Qt's QVulkanWindow and Cré's renderer: when Qt has created the device it
// wraps it in a gpu::Device and starts a render::Renderer; every frame it hands the
// renderer the current swapchain image. It also implements the pixel readback that
// `cre --smoke` uses.

#include "app/viewport/vulkan_viewport.h"
#include "gpu/device.h"
#include "render/renderer.h"

#include <QSize>
#include <QVulkanWindow>

#include <memory>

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
};

} // namespace cre::app
