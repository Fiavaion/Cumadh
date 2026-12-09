#include "platform/viewport_surface.h"

#include <QVulkanInstance>
#include <QWindow>

namespace cumadh::platform {

// Windows and Linux: Qt's own surface for the window, owned and destroyed by Qt
// (viewport_surface.h).
struct ViewportSurface::Impl {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
};

ViewportSurface::ViewportSurface(QWindow& window) : m_impl(std::make_unique<Impl>()) {
    m_impl->surface = QVulkanInstance::surfaceForWindow(&window);
}

ViewportSurface::~ViewportSurface() = default;

VkSurfaceKHR ViewportSurface::surface() const { return m_impl->surface; }

void ViewportSurface::windowChanged() {}

} // namespace cumadh::platform
