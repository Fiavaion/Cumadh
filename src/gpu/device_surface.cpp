// Device::createForSurface: choosing a GPU and creating a device that can present to a
// window surface (ADR-006). Qt's QVulkanWindow used to do this for us; the viewport now
// renders on its own thread with its own swapchain, so the RHI creates the device.

#include "gpu/device.h"

#include <spdlog/spdlog.h>

#include <cstring>
#include <optional>
#include <vector>

namespace cumadh::gpu {
namespace {

struct Candidate {
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    uint32_t queueFamilyIndex = 0;
    bool discrete = false;
};

bool hasSwapchainExtension(const InstanceFunctions& vki, VkPhysicalDevice physicalDevice) {
    uint32_t count = 0;
    vki.vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vki.vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &count, extensions.data());
    for (const VkExtensionProperties& extension : extensions) {
        if (std::strcmp(extension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
            return true;
        }
    }
    return false;
}

// A queue family that can draw (graphics implies transfer) and present to `surface`.
std::optional<uint32_t> presentingGraphicsFamily(const InstanceFunctions& vki,
                                                 VkPhysicalDevice physicalDevice, VkSurfaceKHR surface) {
    uint32_t count = 0;
    vki.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vki.vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &count, families.data());
    for (uint32_t family = 0; family < count; ++family) {
        VkBool32 presents = VK_FALSE;
        vki.vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, family, surface, &presents);
        if ((families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 && presents == VK_TRUE) {
            return family;
        }
    }
    return std::nullopt;
}

// The first discrete GPU that qualifies, else the first that qualifies at all.
std::optional<Candidate> chooseGpu(const InstanceFunctions& vki, VkInstance instance, VkSurfaceKHR surface,
                                   std::string& error) {
    uint32_t count = 0;
    vki.vkEnumeratePhysicalDevices(instance, &count, nullptr);
    std::vector<VkPhysicalDevice> physicalDevices(count);
    vki.vkEnumeratePhysicalDevices(instance, &count, physicalDevices.data());

    std::optional<Candidate> chosen;
    for (VkPhysicalDevice physicalDevice : physicalDevices) {
        VkPhysicalDeviceProperties properties = {};
        vki.vkGetPhysicalDeviceProperties(physicalDevice, &properties);
        const std::optional<uint32_t> family = presentingGraphicsFamily(vki, physicalDevice, surface);
        if (properties.apiVersion < VK_API_VERSION_1_3 || !family ||
            !hasSwapchainExtension(vki, physicalDevice)) {
            spdlog::info("GPU {} skipped: needs Vulkan 1.3, a queue that draws and presents, and swapchains",
                         properties.deviceName);
            continue;
        }
        const bool discrete = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        if (!chosen || (discrete && !chosen->discrete)) {
            chosen = Candidate{physicalDevice, *family, discrete};
        }
    }
    if (!chosen) {
        error =
            count == 0
                ? "no Vulkan GPU was found"
                : "no GPU supports Vulkan 1.3 with a queue that can draw to this window; Cumadh needs 1.3";
    }
    return chosen;
}

} // namespace

std::unique_ptr<Device> Device::createForSurface(const SurfaceDeviceCreateInfo& info, std::string& error) {
    InstanceFunctions vki;
    if (!vki.load(info.getInstanceProcAddr, info.instance, error)) {
        return nullptr;
    }
    const std::optional<Candidate> gpu = chooseGpu(vki, info.instance, info.surface, error);
    if (!gpu) {
        return nullptr;
    }

    // Every supported Vulkan 1.0 feature except robustBufferAccess (as Qt enabled them
    // before ADR-006), plus the two Vulkan 1.3 features the renderer is built on, and,
    // where the GPU has it, the descriptor-indexing feature UDIM material textures use
    // (ARCHITECTURE §6 "descriptor indexing for materials", ADR-018; core in Vulkan 1.2,
    // and in MoltenVK).
    VkPhysicalDeviceVulkan13Features supported13 = {};
    supported13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    VkPhysicalDeviceVulkan12Features supported12 = {};
    supported12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    supported12.pNext = &supported13;
    VkPhysicalDeviceFeatures2 supported = {};
    supported.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    supported.pNext = &supported12;
    vki.vkGetPhysicalDeviceFeatures2(gpu->physicalDevice, &supported);
    if (!supported13.dynamicRendering || !supported13.synchronization2) {
        error = "the GPU lacks Vulkan 1.3 dynamic rendering or synchronization2";
        return nullptr;
    }
    VkPhysicalDeviceVulkan13Features enabled13 = {};
    enabled13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    enabled13.dynamicRendering = VK_TRUE;
    enabled13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceVulkan12Features enabled12 = {};
    enabled12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    enabled12.pNext = &enabled13;
    enabled12.shaderSampledImageArrayNonUniformIndexing =
        supported12.shaderSampledImageArrayNonUniformIndexing;
    VkPhysicalDeviceFeatures2 enabled = {};
    enabled.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    enabled.pNext = &enabled12;
    enabled.features = supported.features;
    enabled.features.robustBufferAccess = VK_FALSE;

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo = {};
    queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueInfo.queueFamilyIndex = gpu->queueFamilyIndex;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    const char* const extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo deviceInfo = {};
    deviceInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    deviceInfo.pNext = &enabled;
    deviceInfo.queueCreateInfoCount = 1;
    deviceInfo.pQueueCreateInfos = &queueInfo;
    deviceInfo.enabledExtensionCount = 1;
    deviceInfo.ppEnabledExtensionNames = extensions;

    VkDevice vkDevice = VK_NULL_HANDLE;
    const VkResult status = vki.vkCreateDevice(gpu->physicalDevice, &deviceInfo, nullptr, &vkDevice);
    if (status != VK_SUCCESS) {
        error =
            "could not create the Vulkan device (VkResult " + std::to_string(static_cast<int>(status)) + ")";
        return nullptr;
    }
    const auto destroyDevice =
        reinterpret_cast<PFN_vkDestroyDevice>(vki.vkGetDeviceProcAddr(vkDevice, "vkDestroyDevice"));
    const auto getDeviceQueue =
        reinterpret_cast<PFN_vkGetDeviceQueue>(vki.vkGetDeviceProcAddr(vkDevice, "vkGetDeviceQueue"));

    DeviceCreateInfo wrapped;
    wrapped.getInstanceProcAddr = info.getInstanceProcAddr;
    wrapped.instance = info.instance;
    wrapped.physicalDevice = gpu->physicalDevice;
    wrapped.device = vkDevice;
    wrapped.queueFamilyIndex = gpu->queueFamilyIndex;
    getDeviceQueue(vkDevice, gpu->queueFamilyIndex, 0, &wrapped.queue);

    std::unique_ptr<Device> device = create(wrapped, error);
    if (!device) {
        destroyDevice(vkDevice, nullptr);
        return nullptr;
    }
    device->m_ownsDevice = true;
    device->m_nonUniformTextureIndexing = enabled12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE;
    return device;
}

} // namespace cumadh::gpu
