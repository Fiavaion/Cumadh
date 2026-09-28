#pragma once

// Vulkan entry points used by the RHI, loaded at run time.
//
// Cré never links the Vulkan loader: the UI layer (Qt) loads it and hands the RHI a
// vkGetInstanceProcAddr. Every function the RHI calls is therefore a pointer in one of
// the tables below, fetched by name when the device is set up. The lists are "X
// macros": each CRE_VK_FN(name) line expands once into a member declaration and once
// into the code that loads it, so adding a function is a one-line change.

#include <vulkan/vulkan.h>

#include <string>

namespace cre::gpu {

// Instance-level functions (they take a VkInstance or VkPhysicalDevice).
#define CRE_VK_INSTANCE_FUNCTIONS(CRE_VK_FN)                                                                 \
    CRE_VK_FN(vkGetDeviceProcAddr)                                                                           \
    CRE_VK_FN(vkGetPhysicalDeviceProperties)                                                                 \
    CRE_VK_FN(vkGetPhysicalDeviceFormatProperties)                                                           \
    CRE_VK_FN(vkGetPhysicalDeviceQueueFamilyProperties)

// Device-level functions. Vulkan 1.3 core only (PRD D3), no extensions.
#define CRE_VK_DEVICE_FUNCTIONS(CRE_VK_FN)                                                                   \
    CRE_VK_FN(vkDeviceWaitIdle)                                                                              \
    CRE_VK_FN(vkQueueSubmit)                                                                                 \
    CRE_VK_FN(vkCreateFence)                                                                                 \
    CRE_VK_FN(vkDestroyFence)                                                                                \
    CRE_VK_FN(vkWaitForFences)                                                                               \
    CRE_VK_FN(vkResetFences)                                                                                 \
    CRE_VK_FN(vkCreateCommandPool)                                                                           \
    CRE_VK_FN(vkDestroyCommandPool)                                                                          \
    CRE_VK_FN(vkAllocateCommandBuffers)                                                                      \
    CRE_VK_FN(vkBeginCommandBuffer)                                                                          \
    CRE_VK_FN(vkEndCommandBuffer)                                                                            \
    CRE_VK_FN(vkResetCommandBuffer)                                                                          \
    CRE_VK_FN(vkCreateImageView)                                                                             \
    CRE_VK_FN(vkDestroyImageView)                                                                            \
    CRE_VK_FN(vkCreateSampler)                                                                               \
    CRE_VK_FN(vkDestroySampler)                                                                              \
    CRE_VK_FN(vkCreateShaderModule)                                                                          \
    CRE_VK_FN(vkDestroyShaderModule)                                                                         \
    CRE_VK_FN(vkCreatePipelineLayout)                                                                        \
    CRE_VK_FN(vkDestroyPipelineLayout)                                                                       \
    CRE_VK_FN(vkCreateGraphicsPipelines)                                                                     \
    CRE_VK_FN(vkDestroyPipeline)                                                                             \
    CRE_VK_FN(vkCreateDescriptorSetLayout)                                                                   \
    CRE_VK_FN(vkDestroyDescriptorSetLayout)                                                                  \
    CRE_VK_FN(vkCreateDescriptorPool)                                                                        \
    CRE_VK_FN(vkDestroyDescriptorPool)                                                                       \
    CRE_VK_FN(vkAllocateDescriptorSets)                                                                      \
    CRE_VK_FN(vkUpdateDescriptorSets)                                                                        \
    CRE_VK_FN(vkCmdPipelineBarrier2)                                                                         \
    CRE_VK_FN(vkCmdBeginRendering)                                                                           \
    CRE_VK_FN(vkCmdEndRendering)                                                                             \
    CRE_VK_FN(vkCmdBindPipeline)                                                                             \
    CRE_VK_FN(vkCmdBindDescriptorSets)                                                                       \
    CRE_VK_FN(vkCmdBindVertexBuffers)                                                                        \
    CRE_VK_FN(vkCmdBindIndexBuffer)                                                                          \
    CRE_VK_FN(vkCmdPushConstants)                                                                            \
    CRE_VK_FN(vkCmdSetViewport)                                                                              \
    CRE_VK_FN(vkCmdSetScissor)                                                                               \
    CRE_VK_FN(vkCmdDraw)                                                                                     \
    CRE_VK_FN(vkCmdDrawIndexed)                                                                              \
    CRE_VK_FN(vkCmdCopyBuffer)                                                                               \
    CRE_VK_FN(vkCmdCopyBufferToImage)                                                                        \
    CRE_VK_FN(vkCmdCopyImageToBuffer)                                                                        \
    CRE_VK_FN(vkCreateQueryPool)                                                                             \
    CRE_VK_FN(vkDestroyQueryPool)                                                                            \
    CRE_VK_FN(vkCmdResetQueryPool)                                                                           \
    CRE_VK_FN(vkCmdWriteTimestamp2)                                                                          \
    CRE_VK_FN(vkGetQueryPoolResults)

struct InstanceFunctions {
#define CRE_VK_DECLARE(name) PFN_##name name = nullptr;
    CRE_VK_INSTANCE_FUNCTIONS(CRE_VK_DECLARE)
#undef CRE_VK_DECLARE

    // Loads every pointer; on failure names the first missing function in `error`.
    bool load(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance, std::string& error);
};

struct DeviceFunctions {
#define CRE_VK_DECLARE(name) PFN_##name name = nullptr;
    CRE_VK_DEVICE_FUNCTIONS(CRE_VK_DECLARE)
#undef CRE_VK_DECLARE

    bool load(PFN_vkGetDeviceProcAddr getDeviceProcAddr, VkDevice device, std::string& error);
};

} // namespace cre::gpu
