#pragma once

// Vulkan entry points used by the RHI, loaded at run time.
//
// Cumadh never links the Vulkan loader: the UI layer (Qt) loads it and hands the RHI a
// vkGetInstanceProcAddr. Every function the RHI calls is therefore a pointer in one of
// the tables below, fetched by name when the device is set up. The lists are "X
// macros": each CUMADH_VK_FN(name) line expands once into a member declaration and once
// into the code that loads it, so adding a function is a one-line change.

#include <vulkan/vulkan.h>

#include <string>

namespace cumadh::gpu {

// Instance-level functions (they take a VkInstance or VkPhysicalDevice). The *SurfaceKHR
// ones come from VK_KHR_surface, which Qt's QVulkanInstance always enables.
#define CUMADH_VK_INSTANCE_FUNCTIONS(CUMADH_VK_FN)                                                           \
    CUMADH_VK_FN(vkGetDeviceProcAddr)                                                                        \
    CUMADH_VK_FN(vkGetPhysicalDeviceProperties)                                                              \
    CUMADH_VK_FN(vkGetPhysicalDeviceFormatProperties)                                                        \
    CUMADH_VK_FN(vkGetPhysicalDeviceQueueFamilyProperties)                                                   \
    CUMADH_VK_FN(vkGetPhysicalDeviceFeatures2)                                                               \
    CUMADH_VK_FN(vkEnumeratePhysicalDevices)                                                                 \
    CUMADH_VK_FN(vkEnumerateDeviceExtensionProperties)                                                       \
    CUMADH_VK_FN(vkCreateDevice)                                                                             \
    CUMADH_VK_FN(vkGetPhysicalDeviceSurfaceSupportKHR)                                                       \
    CUMADH_VK_FN(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                                                  \
    CUMADH_VK_FN(vkGetPhysicalDeviceSurfaceFormatsKHR)                                                       \
    CUMADH_VK_FN(vkGetPhysicalDeviceSurfacePresentModesKHR)

// Device-level functions. Vulkan 1.3 core only (PRD D3), no extensions.
#define CUMADH_VK_DEVICE_FUNCTIONS(CUMADH_VK_FN)                                                             \
    CUMADH_VK_FN(vkDeviceWaitIdle)                                                                           \
    CUMADH_VK_FN(vkDestroyDevice)                                                                            \
    CUMADH_VK_FN(vkGetDeviceQueue)                                                                           \
    CUMADH_VK_FN(vkCreateSemaphore)                                                                          \
    CUMADH_VK_FN(vkDestroySemaphore)                                                                         \
    CUMADH_VK_FN(vkQueueSubmit)                                                                              \
    CUMADH_VK_FN(vkCreateFence)                                                                              \
    CUMADH_VK_FN(vkDestroyFence)                                                                             \
    CUMADH_VK_FN(vkWaitForFences)                                                                            \
    CUMADH_VK_FN(vkResetFences)                                                                              \
    CUMADH_VK_FN(vkCreateCommandPool)                                                                        \
    CUMADH_VK_FN(vkDestroyCommandPool)                                                                       \
    CUMADH_VK_FN(vkAllocateCommandBuffers)                                                                   \
    CUMADH_VK_FN(vkBeginCommandBuffer)                                                                       \
    CUMADH_VK_FN(vkEndCommandBuffer)                                                                         \
    CUMADH_VK_FN(vkResetCommandBuffer)                                                                       \
    CUMADH_VK_FN(vkCreateImageView)                                                                          \
    CUMADH_VK_FN(vkDestroyImageView)                                                                         \
    CUMADH_VK_FN(vkCreateSampler)                                                                            \
    CUMADH_VK_FN(vkDestroySampler)                                                                           \
    CUMADH_VK_FN(vkCreateShaderModule)                                                                       \
    CUMADH_VK_FN(vkDestroyShaderModule)                                                                      \
    CUMADH_VK_FN(vkCreatePipelineLayout)                                                                     \
    CUMADH_VK_FN(vkDestroyPipelineLayout)                                                                    \
    CUMADH_VK_FN(vkCreateGraphicsPipelines)                                                                  \
    CUMADH_VK_FN(vkCreateComputePipelines)                                                                   \
    CUMADH_VK_FN(vkDestroyPipeline)                                                                          \
    CUMADH_VK_FN(vkCreateDescriptorSetLayout)                                                                \
    CUMADH_VK_FN(vkDestroyDescriptorSetLayout)                                                               \
    CUMADH_VK_FN(vkCreateDescriptorPool)                                                                     \
    CUMADH_VK_FN(vkDestroyDescriptorPool)                                                                    \
    CUMADH_VK_FN(vkAllocateDescriptorSets)                                                                   \
    CUMADH_VK_FN(vkUpdateDescriptorSets)                                                                     \
    CUMADH_VK_FN(vkGetFenceStatus)                                                                           \
    CUMADH_VK_FN(vkResetDescriptorPool)                                                                      \
    CUMADH_VK_FN(vkCmdPipelineBarrier2)                                                                      \
    CUMADH_VK_FN(vkCmdBeginRendering)                                                                        \
    CUMADH_VK_FN(vkCmdEndRendering)                                                                          \
    CUMADH_VK_FN(vkCmdBindPipeline)                                                                          \
    CUMADH_VK_FN(vkCmdBindDescriptorSets)                                                                    \
    CUMADH_VK_FN(vkCmdBindVertexBuffers)                                                                     \
    CUMADH_VK_FN(vkCmdBindIndexBuffer)                                                                       \
    CUMADH_VK_FN(vkCmdPushConstants)                                                                         \
    CUMADH_VK_FN(vkCmdSetViewport)                                                                           \
    CUMADH_VK_FN(vkCmdSetScissor)                                                                            \
    CUMADH_VK_FN(vkCmdDraw)                                                                                  \
    CUMADH_VK_FN(vkCmdDrawIndexed)                                                                           \
    CUMADH_VK_FN(vkCmdDispatch)                                                                              \
    CUMADH_VK_FN(vkCmdFillBuffer)                                                                            \
    CUMADH_VK_FN(vkCmdCopyBuffer)                                                                            \
    CUMADH_VK_FN(vkCmdUpdateBuffer)                                                                          \
    CUMADH_VK_FN(vkCmdCopyBufferToImage)                                                                     \
    CUMADH_VK_FN(vkCmdClearColorImage)                                                                       \
    CUMADH_VK_FN(vkCmdCopyImageToBuffer)                                                                     \
    CUMADH_VK_FN(vkCreateQueryPool)                                                                          \
    CUMADH_VK_FN(vkDestroyQueryPool)                                                                         \
    CUMADH_VK_FN(vkCmdResetQueryPool)                                                                        \
    CUMADH_VK_FN(vkCmdWriteTimestamp2)                                                                       \
    CUMADH_VK_FN(vkGetQueryPoolResults)

// VK_KHR_swapchain, loaded only for a device created with it (gpu/swapchain.h).
#define CUMADH_VK_SWAPCHAIN_FUNCTIONS(CUMADH_VK_FN)                                                          \
    CUMADH_VK_FN(vkCreateSwapchainKHR)                                                                       \
    CUMADH_VK_FN(vkDestroySwapchainKHR)                                                                      \
    CUMADH_VK_FN(vkGetSwapchainImagesKHR)                                                                    \
    CUMADH_VK_FN(vkAcquireNextImageKHR)                                                                      \
    CUMADH_VK_FN(vkQueuePresentKHR)

struct InstanceFunctions {
#define CUMADH_VK_DECLARE(name) PFN_##name name = nullptr;
    CUMADH_VK_INSTANCE_FUNCTIONS(CUMADH_VK_DECLARE)
#undef CUMADH_VK_DECLARE

    // Loads every pointer; on failure names the first missing function in `error`.
    bool load(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, std::string& error);
};

struct DeviceFunctions {
#define CUMADH_VK_DECLARE(name) PFN_##name name = nullptr;
    CUMADH_VK_DEVICE_FUNCTIONS(CUMADH_VK_DECLARE)
#undef CUMADH_VK_DECLARE

    bool load(PFN_vkGetDeviceProcAddr getDeviceProcAddr, VkDevice device, std::string& error);
};

struct SwapchainFunctions {
#define CUMADH_VK_DECLARE(name) PFN_##name name = nullptr;
    CUMADH_VK_SWAPCHAIN_FUNCTIONS(CUMADH_VK_DECLARE)
#undef CUMADH_VK_DECLARE

    bool load(PFN_vkGetDeviceProcAddr getDeviceProcAddr, VkDevice device, std::string& error);
};

} // namespace cumadh::gpu
