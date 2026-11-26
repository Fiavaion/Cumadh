#include "gpu/swapchain.h"

#include "gpu/device.h"

#include <spdlog/spdlog.h>

#include <algorithm>

namespace cumadh::gpu {

VkPresentModeKHR choosePresentMode(PresentPreference preference,
                                   const std::vector<VkPresentModeKHR>& available, uint32_t maxImageCount) {
    const auto offered = [&](VkPresentModeKHR mode) {
        return std::find(available.begin(), available.end(), mode) != available.end();
    };
    // MAILBOX needs three images (one shown, one waiting, one drawn into); with fewer,
    // acquire waits for the display after all, so FIFO is the honest choice.
    const bool threeImages = maxImageCount == 0 || maxImageCount >= 3;
    switch (preference) {
    case PresentPreference::Auto:
    case PresentPreference::Mailbox:
        return offered(VK_PRESENT_MODE_MAILBOX_KHR) && threeImages ? VK_PRESENT_MODE_MAILBOX_KHR
                                                                   : VK_PRESENT_MODE_FIFO_KHR;
    case PresentPreference::Immediate:
        return offered(VK_PRESENT_MODE_IMMEDIATE_KHR) ? VK_PRESENT_MODE_IMMEDIATE_KHR
                                                      : VK_PRESENT_MODE_FIFO_KHR;
    case PresentPreference::Fifo: break;
    }
    return VK_PRESENT_MODE_FIFO_KHR; // the one mode every device has
}

const char* presentModeName(VkPresentModeKHR mode) {
    switch (mode) {
    case VK_PRESENT_MODE_FIFO_KHR: return "fifo";
    case VK_PRESENT_MODE_MAILBOX_KHR: return "mailbox";
    case VK_PRESENT_MODE_IMMEDIATE_KHR: return "immediate";
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "fifo-relaxed";
    default: return "other";
    }
}

std::unique_ptr<Swapchain> Swapchain::create(Device& device, VkSurfaceKHR surface,
                                             PresentPreference preference, std::string& error) {
    std::unique_ptr<Swapchain> swapchain(new Swapchain(device, surface));
    if (!swapchain->m_fn.load(device.vkInstance().vkGetDeviceProcAddr, device.handle(), error)) {
        return nullptr;
    }
    const InstanceFunctions& vki = device.vkInstance();
    uint32_t count = 0;
    vki.vkGetPhysicalDeviceSurfaceFormatsKHR(device.physicalDevice(), surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vki.vkGetPhysicalDeviceSurfaceFormatsKHR(device.physicalDevice(), surface, &count, formats.data());
    if (formats.empty()) {
        error = "the window surface offers no image formats";
        return nullptr;
    }
    // UNORM, as QVulkanWindow was asked for before ADR-006; the renderer handles sRGB too.
    VkSurfaceFormatKHR chosen = formats.front();
    for (const VkFormat wanted : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM}) {
        const auto match = std::find_if(formats.begin(), formats.end(),
                                        [wanted](const VkSurfaceFormatKHR& f) { return f.format == wanted; });
        if (match != formats.end()) {
            chosen = *match;
            break;
        }
    }
    if (chosen.format == VK_FORMAT_UNDEFINED) { // "any format": pick ours
        chosen.format = VK_FORMAT_B8G8R8A8_UNORM;
    }
    swapchain->m_format = chosen.format;
    swapchain->m_colorSpace = chosen.colorSpace;
    VkSurfaceCapabilitiesKHR caps = {};
    if (vki.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device.physicalDevice(), surface, &caps) ==
        VK_SUCCESS) {
        swapchain->m_transferSource = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    } else {
        caps.maxImageCount = 2; // unknown: do not count on a third image
    }
    uint32_t modeCount = 0;
    vki.vkGetPhysicalDeviceSurfacePresentModesKHR(device.physicalDevice(), surface, &modeCount, nullptr);
    std::vector<VkPresentModeKHR> modes(modeCount);
    vki.vkGetPhysicalDeviceSurfacePresentModesKHR(device.physicalDevice(), surface, &modeCount, modes.data());
    modes.resize(modeCount);
    swapchain->m_presentMode = choosePresentMode(preference, modes, caps.maxImageCount);
    std::string offered;
    for (const VkPresentModeKHR mode : modes) {
        offered += offered.empty() ? "" : ", ";
        offered += presentModeName(mode);
    }
    spdlog::info("Viewport present mode: {} (the surface offers {}; at most {} images, 0: no limit)",
                 presentModeName(swapchain->m_presentMode), offered, caps.maxImageCount);
    return swapchain;
}

Swapchain::~Swapchain() {
    m_device.waitIdle();
    destroyImages();
    if (m_swapchain != VK_NULL_HANDLE) {
        m_fn.vkDestroySwapchainKHR(m_device.handle(), m_swapchain, nullptr);
    }
}

void Swapchain::destroyImages() {
    const DeviceFunctions& vk = m_device.vk();
    for (const VkImageView view : m_views) {
        vk.vkDestroyImageView(m_device.handle(), view, nullptr);
    }
    for (const VkSemaphore semaphore : m_renderFinished) {
        vk.vkDestroySemaphore(m_device.handle(), semaphore, nullptr);
    }
    m_views.clear();
    m_renderFinished.clear();
    m_images.clear(); // owned by the swapchain
}

SwapchainStatus Swapchain::statusOf(VkResult result) {
    switch (result) {
    case VK_SUCCESS: return SwapchainStatus::Ok;
    case VK_SUBOPTIMAL_KHR:
    case VK_ERROR_OUT_OF_DATE_KHR: return SwapchainStatus::OutOfDate;
    case VK_TIMEOUT:
    case VK_NOT_READY: return SwapchainStatus::Timeout;
    case VK_ERROR_SURFACE_LOST_KHR: return SwapchainStatus::SurfaceLost;
    default: return SwapchainStatus::Failed;
    }
}

VkExtent2D Swapchain::extentFor(const VkSurfaceCapabilitiesKHR& caps, VkExtent2D fallback) {
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) { // the surface takes its size from the swapchain
        extent.width = std::clamp(fallback.width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(fallback.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    return extent;
}

bool Swapchain::matchesSurface(VkExtent2D fallback) const {
    VkSurfaceCapabilitiesKHR caps = {};
    if (m_device.vkInstance().vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_device.physicalDevice(), m_surface,
                                                                        &caps) != VK_SUCCESS) {
        return false; // let resize() find out what is wrong
    }
    const VkExtent2D extent = extentFor(caps, fallback);
    return extent.width == m_extent.width && extent.height == m_extent.height;
}

SwapchainStatus Swapchain::resize(VkExtent2D fallback) {
    m_device.waitIdle(); // no frame may still use the old images or semaphores
    const InstanceFunctions& vki = m_device.vkInstance();
    VkSurfaceCapabilitiesKHR caps = {};
    const VkResult capsResult =
        vki.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_device.physicalDevice(), m_surface, &caps);
    if (capsResult != VK_SUCCESS) {
        return statusOf(capsResult) == SwapchainStatus::SurfaceLost ? SwapchainStatus::SurfaceLost
                                                                    : SwapchainStatus::Failed;
    }
    const VkExtent2D extent = extentFor(caps, fallback);
    if (extent.width == 0 || extent.height == 0) {
        destroyImages();
        if (m_swapchain != VK_NULL_HANDLE) {
            m_fn.vkDestroySwapchainKHR(m_device.handle(), m_swapchain, nullptr);
            m_swapchain = VK_NULL_HANDLE;
        }
        m_extent = {};
        return SwapchainStatus::ZeroSize;
    }

    // MAILBOX needs a third image to render into while one is shown and one waits, or
    // acquire would wait for the display after all.
    const uint32_t fewest = m_presentMode == VK_PRESENT_MODE_MAILBOX_KHR ? 3u : 2u;
    uint32_t imageCount = std::max(caps.minImageCount + 1, fewest);
    if (caps.maxImageCount > 0) {
        imageCount = std::min(imageCount, caps.maxImageCount);
    }
    m_transferSource = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if ((caps.supportedCompositeAlpha & alpha) == 0) {
        for (uint32_t bit = 1; bit <= VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR; bit <<= 1) {
            if ((caps.supportedCompositeAlpha & bit) != 0) {
                alpha = static_cast<VkCompositeAlphaFlagBitsKHR>(bit);
                break;
            }
        }
    }

    VkSwapchainCreateInfoKHR info = {};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = m_surface;
    info.minImageCount = imageCount;
    info.imageFormat = m_format;
    info.imageColorSpace = m_colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (m_transferSource ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = alpha;
    info.presentMode = m_presentMode;
    info.clipped = VK_TRUE;
    info.oldSwapchain = m_swapchain;
    VkSwapchainKHR created = VK_NULL_HANDLE;
    const VkResult result = m_fn.vkCreateSwapchainKHR(m_device.handle(), &info, nullptr, &created);

    destroyImages();
    if (m_swapchain != VK_NULL_HANDLE) {
        m_fn.vkDestroySwapchainKHR(m_device.handle(), m_swapchain, nullptr);
        m_swapchain = VK_NULL_HANDLE;
    }
    m_extent = {};
    if (result != VK_SUCCESS) {
        spdlog::error("The viewport swapchain could not be created (VkResult {})", static_cast<int>(result));
        return statusOf(result) == SwapchainStatus::SurfaceLost ? SwapchainStatus::SurfaceLost
                                                                : SwapchainStatus::Failed;
    }
    m_swapchain = created;
    m_extent = extent;

    uint32_t count = 0;
    m_fn.vkGetSwapchainImagesKHR(m_device.handle(), m_swapchain, &count, nullptr);
    m_images.resize(count);
    m_fn.vkGetSwapchainImagesKHR(m_device.handle(), m_swapchain, &count, m_images.data());
    const DeviceFunctions& vk = m_device.vk();
    for (const VkImage image : m_images) {
        VkImageViewCreateInfo viewInfo = {};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = m_format;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkSemaphoreCreateInfo semaphoreInfo = {};
        semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkImageView view = VK_NULL_HANDLE;
        VkSemaphore semaphore = VK_NULL_HANDLE;
        const bool ok =
            vk.vkCreateImageView(m_device.handle(), &viewInfo, nullptr, &view) == VK_SUCCESS &&
            vk.vkCreateSemaphore(m_device.handle(), &semaphoreInfo, nullptr, &semaphore) == VK_SUCCESS;
        if (view != VK_NULL_HANDLE) {
            m_views.push_back(view);
        }
        if (semaphore != VK_NULL_HANDLE) {
            m_renderFinished.push_back(semaphore);
        }
        if (!ok) {
            spdlog::error("The viewport swapchain's image views could not be created");
            return SwapchainStatus::Failed;
        }
    }
    spdlog::info("Viewport swapchain: {}x{}, {} images, colour format {}, {} present", extent.width,
                 extent.height, m_images.size(), static_cast<int>(m_format), presentModeName(m_presentMode));
    return SwapchainStatus::Ok;
}

SwapchainStatus Swapchain::acquire(VkSemaphore imageReady, uint64_t timeoutNs, uint32_t& imageIndex) {
    const VkResult result = m_fn.vkAcquireNextImageKHR(m_device.handle(), m_swapchain, timeoutNs, imageReady,
                                                       VK_NULL_HANDLE, &imageIndex);
    // A suboptimal image is still acquired (and its semaphore will signal): use it.
    return result == VK_SUBOPTIMAL_KHR ? SwapchainStatus::Ok : statusOf(result);
}

SwapchainStatus Swapchain::present(uint32_t imageIndex) {
    VkPresentInfoKHR info = {};
    info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &m_renderFinished[imageIndex];
    info.swapchainCount = 1;
    info.pSwapchains = &m_swapchain;
    info.pImageIndices = &imageIndex;
    return statusOf(m_fn.vkQueuePresentKHR(m_device.queue(), &info));
}

} // namespace cumadh::gpu
