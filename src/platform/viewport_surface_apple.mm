#include "platform/viewport_surface.h"

#include <QVulkanInstance>
#include <QWindow>
#include <qpa/qplatformwindow.h>

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#define VK_USE_PLATFORM_METAL_EXT
#include <vulkan/vulkan_metal.h>

// Compiled with ARC (-fobjc-arc, src/platform/CMakeLists.txt): Impl's layer pointer is strong.

namespace cumadh::platform {

// macOS: Cumadh's own CAMetalLayer and the surface made on it (viewport_surface.h).
struct ViewportSurface::Impl {
    QWindow* window = nullptr;
    CAMetalLayer* layer = nil;
    VkInstance instance = VK_NULL_HANDLE;
    PFN_vkDestroySurfaceKHR destroySurface = nullptr;
    VkSurfaceKHR surface = VK_NULL_HANDLE;

    // The layer covers the whole view, at the screen's own pixel ratio. Set explicitly on every
    // change, not by autoresizing, which Qt's own container layer has seen drift out of step
    // (qnsview_drawing.mm), and without CALayer's implicit animations. In native units, from
    // the platform window: QWindow's size and devicePixelRatio() include QT_SCALE_FACTOR (some
    // smokes set it), and with them the layer covered only part of the view.
    void fitToWindow() const {
        const QPlatformWindow* native = window->handle();
        if (native == nullptr) {
            return;
        }
        const QSize points = native->geometry().size(); // Cocoa geometry is in points
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        layer.frame = CGRectMake(0, 0, points.width(), points.height());
        layer.contentsScale = native->devicePixelRatio();
        [CATransaction commit];
    }
};

ViewportSurface::ViewportSurface(QWindow& window) : m_impl(std::make_unique<Impl>()) {
    QVulkanInstance* vulkan = window.vulkanInstance();
    if (vulkan == nullptr) {
        return;
    }
    // winId() makes the native window if there is none yet; it is the window's NSView.
    NSView* view = (__bridge NSView*)reinterpret_cast<void*>(window.winId());
    CALayer* host = view != nil ? view.layer : nil;
    const auto createSurface =
        reinterpret_cast<PFN_vkCreateMetalSurfaceEXT>(vulkan->getInstanceProcAddr("vkCreateMetalSurfaceEXT"));
    const auto destroySurface =
        reinterpret_cast<PFN_vkDestroySurfaceKHR>(vulkan->getInstanceProcAddr("vkDestroySurfaceKHR"));
    if (host == nil || createSurface == nullptr || destroySurface == nullptr) {
        return;
    }

    m_impl->window = &window;
    m_impl->layer = [CAMetalLayer layer];
    m_impl->layer.name = @"Cumadh viewport layer";
    m_impl->layer.opaque = YES;
    m_impl->fitToWindow();
    [host addSublayer:m_impl->layer]; // above Qt's content layer, which stays undrawn

    VkMetalSurfaceCreateInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT;
    info.pLayer = m_impl->layer;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (createSurface(vulkan->vkInstance(), &info, nullptr, &surface) != VK_SUCCESS) {
        [m_impl->layer removeFromSuperlayer];
        m_impl->layer = nil;
        return;
    }
    m_impl->instance = vulkan->vkInstance();
    m_impl->destroySurface = destroySurface;
    m_impl->surface = surface;
}

ViewportSurface::~ViewportSurface() {
    if (m_impl->surface != VK_NULL_HANDLE) {
        m_impl->destroySurface(m_impl->instance, m_impl->surface, nullptr);
    }
    [m_impl->layer removeFromSuperlayer];
}

VkSurfaceKHR ViewportSurface::surface() const { return m_impl->surface; }

void ViewportSurface::windowChanged() {
    if (m_impl->layer != nil) {
        m_impl->fitToWindow();
    }
}

} // namespace cumadh::platform
