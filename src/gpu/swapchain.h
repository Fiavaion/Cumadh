#pragma once

// A window's swapchain: the images the viewport renders into and presents (ADR-006).
//
// Present mode (ADR-032): MAILBOX where the surface offers it (no tearing, and present
// never waits for the display), else FIFO (vsync, which every device has). IMMEDIATE only
// when asked for (it tears). Every image has its own "render finished" semaphore, so a semaphore is never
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

namespace cumadh::gpu {

class Device;

// Which present mode to ask for. Auto: MAILBOX if offered, else FIFO. Any other choice the
// surface does not offer falls back to FIFO.
enum class PresentPreference { Auto, Fifo, Mailbox, Immediate };

// The present mode `preference` gets among the surface's `available` modes, for a surface
// that allows at most `maxImageCount` images (0: no limit). MAILBOX needs three.
VkPresentModeKHR choosePresentMode(PresentPreference preference,
                                   const std::vector<VkPresentModeKHR>& available, uint32_t maxImageCount);
// "fifo", "mailbox", "immediate", "fifo-relaxed" or "other", for logs and benchmark reports.
const char* presentModeName(VkPresentModeKHR mode);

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
    // first otherwise) and the present mode. Images are made by the first resize().
    static std::unique_ptr<Swapchain> create(Device& device, VkSurfaceKHR surface,
                                             PresentPreference preference, std::string& error);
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
    VkPresentModeKHR presentMode() const { return m_presentMode; }
    // True when present and acquire wait for the display (FIFO), so the display paces the
    // frames; false when the caller must pace itself (MAILBOX, IMMEDIATE).
    bool presentPaces() const {
        return m_presentMode == VK_PRESENT_MODE_FIFO_KHR || m_presentMode == VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    }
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
    VkPresentModeKHR m_presentMode = VK_PRESENT_MODE_FIFO_KHR;
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkExtent2D m_extent{};
    bool m_transferSource = false;
    std::vector<VkImage> m_images;
    std::vector<VkImageView> m_views;
    std::vector<VkSemaphore> m_renderFinished;
};

} // namespace cumadh::gpu
