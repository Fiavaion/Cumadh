#pragma once

// Pipeline barriers (Vulkan 1.3 synchronization2), spelled out one field at a time.
//
// A barrier says: "work in `src` stages that did `src` accesses must finish, and its
// writes be made visible, before work in `dst` stages does `dst` accesses". An image
// barrier can also change the image's layout on the way.

#include "gpu/vulkan_functions.h"

namespace cumadh::gpu {

struct ImageTransition {
    VkImage image = VK_NULL_HANDLE;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageLayout from = VK_IMAGE_LAYOUT_UNDEFINED; // UNDEFINED discards the contents
    VkImageLayout to = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 srcStage = VK_PIPELINE_STAGE_2_NONE;
    VkAccessFlags2 srcAccess = VK_ACCESS_2_NONE;
    VkPipelineStageFlags2 dstStage = VK_PIPELINE_STAGE_2_NONE;
    VkAccessFlags2 dstAccess = VK_ACCESS_2_NONE;
    uint32_t levelCount = 1; // mip levels from 0
};

void transitionImage(const DeviceFunctions& vk, VkCommandBuffer commands, const ImageTransition& transition);

// A barrier over all memory, without layout changes.
void memoryBarrier(const DeviceFunctions& vk, VkCommandBuffer commands, VkPipelineStageFlags2 srcStage,
                   VkAccessFlags2 srcAccess, VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess);

} // namespace cumadh::gpu
