#pragma once

// One sample of pointer input (pen, eraser, puck or mouse), Qt-free (PRD M1 "tablet
// input"; ARCHITECTURE §3). The app converts QTabletEvent and QMouseEvent into these
// (app/viewport/pointer_input.h) and records them in an input::InputRecorder; M2's
// stroke pipeline reads them from there to drive size and strength on pressure
// (MUDBOX_PARITY §3 "Strength on Pressure, Size on Pressure").
//
// Units follow Qt's QTabletEvent, so no information is lost in the conversion:
//   position  viewport pixels (device-independent), origin top-left
//   pressure  0 (no contact) .. 1 (full pressure)
//   tiltX/Y   degrees from the vertical, -60..60 on common tablets; positive X tilts
//             toward the right, positive Y toward the user
//   rotation  degrees of barrel rotation (art pens, 4D mice), -180..180
// A mouse has no pressure sensor: its samples carry pressure 1.0 so a mouse stroke
// sculpts at full strength, as in Mudbox.

#include "core/math/vec.h"

#include <cstdint>

namespace cumadh::input {

// Which end or kind of tool produced the sample.
enum class PointerKind : uint8_t {
    Unknown,
    Pen,    // the tip of a stylus
    Eraser, // the other end of a stylus
    Cursor, // a tablet puck with crosshairs
    Finger, // touch
    Mouse,
};

// What kind of device the tool belongs to.
enum class PointerDevice : uint8_t {
    Unknown,
    Mouse,
    Stylus,
    Airbrush, // a stylus with a tangential-pressure wheel
    Puck,
    TouchScreen,
    TouchPad,
};

enum class PointerPhase : uint8_t {
    Hover,   // moving without contact (pen in proximity, no button down)
    Press,   // contact or a button went down
    Move,    // moving with contact or a button held
    Release, // contact or the last button ended
};

struct PointerSample {
    double timeSeconds = 0.0; // the event's timestamp; only differences are meaningful
    Vec2 position;
    float pressure = 0.0f;
    float tiltX = 0.0f;
    float tiltY = 0.0f;
    float rotation = 0.0f;
    PointerKind kind = PointerKind::Unknown;
    PointerDevice device = PointerDevice::Unknown;
    PointerPhase phase = PointerPhase::Hover;
    uint8_t buttons = 0; // bit 0 left / tip, bit 1 right, bit 2 middle, bit 3+ barrel buttons

    friend bool operator==(const PointerSample&, const PointerSample&) = default;
};

// Pressure that drivers report outside 0..1 (some report 1.0001, a few report negative
// values on lift-off), or NaN, is clamped into range: NaN becomes 0.
float clampPressure(float pressure);

// The sample with pressure clamped, tilt clamped to -90..90 and rotation wrapped into
// (-180, 180]. Non-finite tilt or rotation becomes 0.
PointerSample normalized(PointerSample sample);

// A mouse sample: pressure 1.0, no tilt or rotation.
PointerSample mouseSample(double timeSeconds, Vec2 position, PointerPhase phase, uint8_t buttons);

} // namespace cumadh::input
