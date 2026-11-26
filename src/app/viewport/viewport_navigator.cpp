#include "app/viewport/viewport_navigator.h"

#include "app/viewport/vulkan_viewport.h"
#include "core/mesh/mesh.h"
#include "core/mesh/raycast.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"
#include "core/scene/scene.h"

#include <QMouseEvent>
#include <QSize>
#include <QWheelEvent>

#include <mutex>
#include <optional>

namespace cumadh::app {
namespace {

input::MouseButton toButton(Qt::MouseButton button) {
    switch (button) {
    case Qt::LeftButton: return input::MouseButton::Left;
    case Qt::MiddleButton: return input::MouseButton::Middle;
    case Qt::RightButton: return input::MouseButton::Right;
    default: return input::MouseButton::None;
    }
}

input::Modifiers toModifiers(Qt::KeyboardModifiers modifiers) {
    input::Modifiers result = input::NoModifier;
    if (modifiers & Qt::ShiftModifier) {
        result |= input::Shift;
    }
    if (modifiers & Qt::ControlModifier) {
        result |= input::Ctrl;
    }
    if (modifiers & Qt::AltModifier) {
        result |= input::Alt;
    }
    if (modifiers & Qt::MetaModifier) {
        result |= input::Meta;
    }
    return result;
}

Vec2 toVec2(QPointF p) { return {static_cast<float>(p.x()), static_cast<float>(p.y())}; }

} // namespace

ViewportNavigator::ViewportNavigator(VulkanViewport* viewport) : QObject(viewport), m_viewport(viewport) {
    m_viewport->installEventFilter(this);
}

bool ViewportNavigator::eventFilter(QObject* watched, QEvent* event) {
    if (watched != m_viewport) {
        return false;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseMove: return handleMouse(event->type(), *static_cast<QMouseEvent*>(event));
    case QEvent::Wheel: {
        // §2 wheel zoom. One detent is 120 eighths of a degree; smooth wheels and
        // touchpads report fractions of that.
        const auto* wheel = static_cast<QWheelEvent*>(event);
        const float notches = static_cast<float>(wheel->angleDelta().y()) / 120.0f;
        const QSize size = m_viewport->size();
        if (notches != 0.0f &&
            m_controller.wheel(notches, toModifiers(wheel->modifiers()), toVec2(wheel->position()),
                               m_viewport->camera(), Vec2{float(size.width()), float(size.height())})) {
            m_viewport->notifyCameraChanged();
            return true;
        }
        return false;
    }
    case QEvent::FocusOut:
        m_controller.cancel(); // a gesture cannot continue without its button-up
        return false;
    default: return false;
    }
}

bool ViewportNavigator::handleMouse(QEvent::Type type, const QMouseEvent& event) {
    const Vec2 position = toVec2(event.position());
    if (type == QEvent::MouseButtonPress) {
        return m_controller.press(toButton(event.button()), toModifiers(event.modifiers()), position);
    }
    if (type == QEvent::MouseMove) {
        const QSize size = m_viewport->size();
        const bool navigating = m_controller.move(position, m_viewport->camera(),
                                                  Vec2{float(size.width()), float(size.height())});
        if (m_controller.dragging() != input::NavAction::None) {
            m_viewport->notifyCameraChanged();
        }
        return navigating;
    }
    const bool wasNavigating = m_controller.active();
    const input::NavAction click = m_controller.release(toButton(event.button()), position);
    if (click == input::NavAction::Pivot && m_tumbleOnObject) {
        pivotAt(event.position());
    }
    return wasNavigating;
}

bool ViewportNavigator::pivotAt(QPointF pixel) {
    const Scene* scene = m_viewport->scene();
    if (scene == nullptr) {
        return false;
    }
    const std::unique_lock<std::timed_mutex> meshes = m_viewport->tryLockMeshes();
    if (!meshes.owns_lock()) {
        return false; // a stroke or an undo is writing the meshes
    }
    const QSize size = m_viewport->size();
    const Ray ray =
        rayThroughPixel(m_viewport->camera(), toVec2(pixel), Vec2{float(size.width()), float(size.height())});
    // The nearest hit on any visible object: hidden objects cannot be picked.
    std::optional<RayHit> hit;
    for (const SceneObject& object : scene->objects) {
        if (!object.visible) {
            continue;
        }
        const std::optional<RayHit> objectHit = object.mesh.raycast(ray); // the active level's BVH
        if (objectHit && (!hit || objectHit->distance < hit->distance)) {
            hit = objectHit;
        }
    }
    if (!hit) {
        return false;
    }
    setTumblePivot(m_viewport->camera(), hit->point); // §2 tumble on object: the view stays still
    m_viewport->notifyCameraChanged();
    return true;
}

} // namespace cumadh::app
