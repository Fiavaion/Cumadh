#pragma once

// A window's swapchain: the images the viewport renders into and presents (ADR-006).
//
// Present mode is FIFO (vsync): always available and the pacing the viewport wants.
// Every image has its own "render finished" semaphore, so a semaphore is never
// signalled again while the presentation engine may still wait on it.
//
// Threading: like Device, use it from the one thread that renders (the viewport's
// render thread). The surface belongs to the window system layer (Qt) and must outlive
// the Swapchain.

#include "gpu/vulkan_functions.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cre::gpu {

class Device;

enum class SwapchainStatus {
    Ok,
    OutOfDate,   // the surface changed (resize): call resize() and try again
    ZeroSize,    // the window has no area (minimised): nothing to render into
    Timeout,     // no image became available in time; try again later
    SurfaceLost, // the window's surface is gone; the swapchain cannot be rebuilt on it
    Failed,      // anything else (device lost, out of memory)
};

class Swapchain {
  public:
    // Picks the colour format (B8G8R8A8 or R8G8B8A8 UNORM preferred, the surface's
    // first otherwise). Images are made by the first resize().
    static std::unique_ptr<Swapchain> create(Device& device, VkSurfaceKHR surface, std::string& error);
    ~Swapchain();

    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    // (Re)creates the images for the surface's current size, or `fallback` (in pixels)
    // where the surface leaves the size to the application. Waits for the device to be
    // idle first. ZeroSize leaves no images.
    SwapchainStatus resize(VkExtent2D fallback);
    // True if the images still have the size resize() would give them now. The window
    // can change size in pixels without the UI noticing (a DPI change keeps its size in
    // points), so the render thread checks this before every frame.
    bool matchesSurface(VkExtent2D fallback) const;

    // Acquires the next image, signalling `imageReady` when it may be written.
    SwapchainStatus acquire(VkSemaphore imageReady, uint64_t timeoutNs, uint32_t& imageIndex);
    // Queues image `imageIndex` for presentation after renderFinished(imageIndex).
    // A suboptimal present is reported as OutOfDate, so the caller rebuilds next frame.
    SwapchainStatus present(uint32_t imageIndex);

    bool valid() const { return m_swapchain != VK_NULL_HANDLE; }
    VkFormat format() const { return m_format; }
    VkExtent2D extent() const { return m_extent; }
    // True if images can be copied out (readback): TRANSFER_SRC usage was available.
    bool transferSource() const { return m_transferSource; }
    VkImage image(uint32_t index) const { return m_images[index]; }
    VkImageView view(uint32_t index) const { return m_views[index]; }
    // Signal this when rendering into image `index` is done; present() waits on it.
    VkSemaphore renderFinished(uint32_t index) const { return m_renderFinished[index]; }

  private:
    Swapchain(Device& device, VkSurfaceKHR surface) : m_device(device), m_surface(surface) {}
    void destroyImages();
    static VkExtent2D extentFor(const VkSurfaceCapabilitiesKHR& caps, VkExtent2D fallback);
    static SwapchainStatus statusOf(VkResult result);

    Device& m_device;
    VkSurfaceKHR m_surface;
    SwapchainFunctions m_fn;
    VkFormat m_format = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR m_colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkExtent2D m_extent{};
    bool m_transferSource = false;
    std::vector<VkImage> m_images;
    std::vector<VkImageView> m_views;
    std::vector<VkSemaphore> m_renderFinished;
};

} // namespace cre::gpu
