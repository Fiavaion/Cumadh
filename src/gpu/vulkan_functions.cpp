#include "gpu/vulkan_functions.h"

namespace cumadh::gpu {

bool InstanceFunctions::load(PFN_vkGetInstanceProcAddr getInstanceProcAddr, VkInstance instance,
                             std::string& error) {
#define CUMADH_VK_LOAD(name)                                                                                 \
    name = reinterpret_cast<PFN_##name>(getInstanceProcAddr(instance, #name));                               \
    if (name == nullptr) {                                                                                   \
        error = "Vulkan instance function " #name " is not available";                                       \
        return false;                                                                                        \
    }
    CUMADH_VK_INSTANCE_FUNCTIONS(CUMADH_VK_LOAD)
#undef CUMADH_VK_LOAD
    return true;
}

bool DeviceFunctions::load(PFN_vkGetDeviceProcAddr getDeviceProcAddr, VkDevice device, std::string& error) {
#define CUMADH_VK_LOAD(name)                                                                                 \
    name = reinterpret_cast<PFN_##name>(getDeviceProcAddr(device, #name));                                   \
    if (name == nullptr) {                                                                                   \
        error = "Vulkan device function " #name " is not available (the device needs Vulkan 1.3)";           \
        return false;                                                                                        \
    }
    CUMADH_VK_DEVICE_FUNCTIONS(CUMADH_VK_LOAD)
#undef CUMADH_VK_LOAD
    return true;
}

bool SwapchainFunctions::load(PFN_vkGetDeviceProcAddr getDeviceProcAddr, VkDevice device,
                              std::string& error) {
#define CUMADH_VK_LOAD(name)                                                                                 \
    name = reinterpret_cast<PFN_##name>(getDeviceProcAddr(device, #name));                                   \
    if (name == nullptr) {                                                                                   \
        error = "Vulkan swapchain function " #name " is not available";                                      \
        return false;                                                                                        \
    }
    CUMADH_VK_SWAPCHAIN_FUNCTIONS(CUMADH_VK_LOAD)
#undef CUMADH_VK_LOAD
    return true;
}

} // namespace cumadh::gpu
