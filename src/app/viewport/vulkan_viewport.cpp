#include "app/viewport/vulkan_viewport.h"

#include "app/viewport/viewport_renderer.h"
#include "core/math/bounds.h"
#include "core/mesh/mesh.h"
#include "core/scene/navigation.h"

#include <QVulkanFunctions>
#include <QVulkanInstance>

#include <spdlog/spdlog.h>

namespace cre::app {
namespace {

constexpr float kDegrees = 3.14159265359f / 180.0f;

} // namespace

VulkanViewport::VulkanViewport() {
    // Prefer UNORM formats; sRGB ones also work (the renderer compensates).
    setPreferredColorFormats({VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM});

    // The default view looks at the model from the front right, slightly from above.
    m_camera.yaw = 30.0f * kDegrees;
    m_camera.pitch = -15.0f * kDegrees;

    // The renderer uses two Vulkan 1.3 features that must be switched on when the
    // device is created: dynamic rendering and synchronization2. Qt calls this while
    // creating the device; everything else stays as Qt enables it by default (all
    // supported Vulkan 1.0 features except robustBufferAccess).
    setEnabledFeaturesModifier([this](VkPhysicalDeviceFeatures2& features) {
        QVulkanInstance* instance = vulkanInstance();
        const auto getFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
            instance->getInstanceProcAddr("vkGetPhysicalDeviceFeatures2"));
        if (physicalDeviceProperties()->apiVersion < VK_API_VERSION_1_3 || getFeatures2 == nullptr) {
            instance->functions()->vkGetPhysicalDeviceFeatures(physicalDevice(), &features.features);
            features.features.robustBufferAccess = VK_FALSE;
            return; // gpu::Device::create reports the missing Vulkan 1.3
        }
        VkPhysicalDeviceVulkan13Features supported13 = {};
        supported13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        VkPhysicalDeviceFeatures2 supported = {};
        supported.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        supported.pNext = &supported13;
        getFeatures2(physicalDevice(), &supported);

        features.features = supported.features;
        features.features.robustBufferAccess = VK_FALSE;
        m_enabledVulkan13 = {};
        m_enabledVulkan13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        m_enabledVulkan13.dynamicRendering = supported13.dynamicRendering;
        m_enabledVulkan13.synchronization2 = supported13.synchronization2;
        features.pNext = &m_enabledVulkan13;
        if (!supported13.dynamicRendering || !supported13.synchronization2) {
            spdlog::error("The GPU lacks Vulkan 1.3 dynamic rendering or synchronization2");
        }
    });
}

QVulkanWindowRenderer* VulkanViewport::createRenderer() {
    m_renderer = new ViewportRenderer(this);
    return m_renderer;
}

bool VulkanViewport::setMesh(std::shared_ptr<const Mesh> mesh, QString* error) {
    m_mesh = std::move(mesh);
    m_framePending = true;
    const bool uploaded = m_renderer == nullptr || m_renderer->uploadMesh(error);
    if (!uploaded) {
        m_mesh.reset();
    }
    requestUpdate();
    return uploaded;
}

float VulkanViewport::aspectRatio() const {
    const QSize size = swapChainImageSize();
    if (size.width() <= 0 || size.height() <= 0) {
        return 1.0f;
    }
    return static_cast<float>(size.width()) / static_cast<float>(size.height());
}

void VulkanViewport::notifyCameraChanged() {
    emit cameraChanged();
    requestUpdate();
}

void VulkanViewport::frameAll() {
    Aabb bounds;
    if (m_mesh) {
        bounds = boundsOf(m_mesh->positions);
    }
    frameBox(m_camera, bounds, aspectRatio()); // an empty box frames the unit cube
    notifyCameraChanged();
}

void VulkanViewport::frameSelection() { frameAll(); }

void VulkanViewport::storeBookmark(int slot) {
    m_bookmarks.store(slot, m_camera);
    emit bookmarksChanged();
}

bool VulkanViewport::recallBookmark(int slot) {
    const std::optional<Camera> stored = m_bookmarks.recall(slot);
    if (!stored) {
        return false;
    }
    m_camera = *stored;
    notifyCameraChanged();
    return true;
}

bool VulkanViewport::takeFramePending() {
    // Framing needs the final aspect ratio, known once the swapchain exists.
    if (!m_framePending || swapChainImageSize().isEmpty()) {
        return false;
    }
    m_framePending = false;
    return true;
}

void VulkanViewport::setDisplayOptions(const render::DisplayOptions& options) {
    m_displayOptions = options;
    requestUpdate();
}

void VulkanViewport::notifyFramePresented() {
    ++m_framesPresented;
    emit framePresented(m_framesPresented);
}

void VulkanViewport::reportRenderError(const QString& message) { emit renderError(message); }

void VulkanViewport::requestReadback() {
    if (m_renderer != nullptr) {
        m_renderer->requestReadback();
    }
}

bool VulkanViewport::readbackRecorded() const {
    return m_renderer != nullptr && m_renderer->readbackRecorded();
}

ReadbackImage VulkanViewport::takeReadback() {
    if (m_renderer == nullptr) {
        ReadbackImage image;
        image.error = QStringLiteral("the viewport has no renderer yet");
        return image;
    }
    return m_renderer->takeReadback();
}

} // namespace cre::app
