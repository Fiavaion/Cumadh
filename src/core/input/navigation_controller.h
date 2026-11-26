#pragma once

// Turns a stream of mouse events into camera gestures, using a navigation scheme
// (MUDBOX_PARITY §2). Qt-free: the app translates QMouseEvent / QWheelEvent into these
// calls (app/viewport/viewport_navigator.h), and the unit tests call them directly.
//
// A gesture starts on a button press whose button and modifiers the scheme binds to a
// drag or a click. While the button is held, motion beyond the click tolerance makes
// it a drag and moves the camera; releasing without such motion makes it a click. The
// modifiers are read at the press only: releasing Alt mid-drag keeps tumbling until the
// button is released, as in Maya.

#include "core/input/navigation_scheme.h"
#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "core/scene/navigation.h"

namespace cumadh::input {

class NavigationController {
  public:
    NavigationController() : m_scheme(builtinSchemes().front()) {}

    void setScheme(const NavigationScheme& scheme) {
        cancel();
        m_scheme = scheme;
    }
    const NavigationScheme& scheme() const { return m_scheme; }

    NavigationSettings& settings() { return m_settings; }
    const NavigationSettings& settings() const { return m_settings; }

    // A button went down at `position` (pixels). Returns true if the scheme binds it,
    // i.e. a navigation gesture has started and the event belongs to navigation.
    bool press(MouseButton button, Modifiers modifiers, Vec2 position);

    // The pointer moved. Applies the drag to `camera` and returns true while a gesture
    // is active (the event belongs to navigation).
    bool move(Vec2 position, Camera& camera, Vec2 viewportPixels);

    // A button went up. Ends the gesture if it is the gesture's button. Returns the
    // click action (NavAction::Pivot) when the gesture was a bound click; the caller
    // performs it, since it needs the scene (a pick under `position`).
    NavAction release(MouseButton button, Vec2 position);

    // Wheel motion in notches (one detent = 1; forward is positive). Returns true if
    // the scheme binds the wheel with these modifiers and the camera was zoomed.
    bool wheel(float notches, Modifiers modifiers, Vec2 cursor, Camera& camera, Vec2 viewportPixels);

    // Abandons any gesture (focus lost, scheme changed).
    void cancel() { m_active = false; }

    bool active() const { return m_active; }
    // The drag action in progress, or None before the drag passes the click tolerance.
    NavAction dragging() const { return m_active && m_moved ? m_dragAction : NavAction::None; }

  private:
    NavigationScheme m_scheme;
    NavigationSettings m_settings;

    bool m_active = false;
    bool m_moved = false; // passed the click tolerance
    // A dolly drag follows one axis, the one it set out along (see move()).
    bool m_dollyVertical = false;
    MouseButton m_button = MouseButton::None;
    NavAction m_dragAction = NavAction::None;
    NavAction m_clickAction = NavAction::None;
    Vec2 m_pressPosition;
    Vec2 m_lastPosition;
};

} // namespace cumadh::input
