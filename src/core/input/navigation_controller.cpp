#include "core/input/navigation_controller.h"

namespace cre::input {

bool NavigationController::press(MouseButton button, Modifiers modifiers, Vec2 position) {
    if (m_active) {
        return true; // a second button during a gesture is swallowed, not a new gesture
    }
    const NavAction drag = m_scheme.match(InputKind::Drag, button, modifiers);
    const NavAction click = m_scheme.match(InputKind::Click, button, modifiers);
    if (drag == NavAction::None && click == NavAction::None) {
        return false;
    }
    m_active = true;
    m_moved = false;
    m_button = button;
    m_dragAction = drag;
    m_clickAction = click;
    m_pressPosition = position;
    m_lastPosition = position;
    return true;
}

bool NavigationController::move(Vec2 position, Camera& camera, Vec2 viewportPixels) {
    if (!m_active) {
        return false;
    }
    if (!m_moved) {
        if (length(position - m_pressPosition) < m_settings.clickTolerancePixels) {
            return true; // still a possible click
        }
        m_moved = true;
        // The drag starts from the press, so the motion inside the tolerance counts.
    }
    const Vec2 delta = position - m_lastPosition;
    m_lastPosition = position;
    switch (m_dragAction) {
    case NavAction::Tumble: tumble(camera, delta, m_settings); break;
    case NavAction::Track: track(camera, delta, viewportPixels.y); break;
    case NavAction::Dolly: dollyDrag(camera, delta, m_settings); break;
    default: break; // a click-only chord: motion does nothing
    }
    return true;
}

NavAction NavigationController::release(MouseButton button, Vec2 position) {
    if (!m_active || button != m_button) {
        return NavAction::None;
    }
    m_active = false;
    const bool click = !m_moved && length(position - m_pressPosition) < m_settings.clickTolerancePixels;
    return click ? m_clickAction : NavAction::None;
}

bool NavigationController::wheel(float notches, Modifiers modifiers, Vec2 cursor, Camera& camera,
                                 Vec2 viewportPixels) {
    if (m_scheme.match(InputKind::Wheel, MouseButton::None, modifiers) != NavAction::Zoom) {
        return false;
    }
    wheelZoom(camera, notches, cursor, viewportPixels, m_settings);
    return true;
}

} // namespace cre::input
