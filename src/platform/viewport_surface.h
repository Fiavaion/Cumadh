#pragma once

// The Vulkan surface the viewport's render thread draws to (ARCHITECTURE ADR-036).
//
// Windows and Linux: the surface Qt made for the window (QVulkanInstance::surfaceForWindow),
// which Qt owns.
//
// macOS: a CAMetalLayer of Cumadh's own over the window's content, and a surface made on it
// (VK_EXT_metal_surface, which Qt's instance enables). Qt's own layer for a Vulkan window is a
// QMetalLayer, which locks itself whenever it is marked as needing display and is unlocked
// only by the main thread's display pass. MoltenVK marks the layer at every vkQueuePresentKHR
// (for VK_KHR_incremental_present), and Cumadh presents on its render thread (ADR-006), so the
// render thread took Qt's lock and kept it: Qt then deferred every update request, timed out
// its own redraws ("Timed out waiting for display lock") and the window was never exposed.
// Cumadh's layer has no such lock; Qt's layer stays below it, displayed by the main thread.
//
// This header is Qt-free (QWindow is only named); the implementation needs a running
// QGuiApplication, so it lives in cumadh_platform_gui, which only the application links.

#include <vulkan/vulkan.h>

#include <memory>

class QWindow;

namespace cumadh::platform {

class ViewportSurface {
  public:
    // Makes the surface for `window`, which must have a QVulkanInstance. surface() is
    // VK_NULL_HANDLE if that failed. Main thread only.
    explicit ViewportSurface(QWindow& window);
    // Destroys what this object made. Only once no swapchain uses the surface (the render
    // thread has been joined). Main thread only.
    ~ViewportSurface();
    ViewportSurface(const ViewportSurface&) = delete;
    ViewportSurface& operator=(const ViewportSurface&) = delete;

    VkSurfaceKHR surface() const;

    // The window was resized or moved to a screen with another pixel ratio: keep the layer's
    // size and scale in step (macOS), before the next frame is asked for. Main thread only.
    void windowChanged();

  private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace cumadh::platform
