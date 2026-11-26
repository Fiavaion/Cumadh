#include "core/input/pointer_sample.h"

#include <algorithm>
#include <cmath>

namespace cumadh::input {
namespace {

float finiteOrZero(float value) { return std::isfinite(value) ? value : 0.0f; }

} // namespace

float clampPressure(float pressure) {
    if (std::isnan(pressure)) {
        return 0.0f;
    }
    return std::clamp(pressure, 0.0f, 1.0f);
}

PointerSample normalized(PointerSample sample) {
    sample.pressure = clampPressure(sample.pressure);
    sample.tiltX = std::clamp(finiteOrZero(sample.tiltX), -90.0f, 90.0f);
    sample.tiltY = std::clamp(finiteOrZero(sample.tiltY), -90.0f, 90.0f);
    float rotation = std::fmod(finiteOrZero(sample.rotation), 360.0f); // (-360, 360)
    if (rotation > 180.0f) {
        rotation -= 360.0f;
    } else if (rotation <= -180.0f) {
        rotation += 360.0f;
    }
    sample.rotation = rotation;
    return sample;
}

PointerSample mouseSample(double timeSeconds, Vec2 position, PointerPhase phase, uint8_t buttons) {
    PointerSample sample;
    sample.timeSeconds = timeSeconds;
    sample.position = position;
    sample.pressure = 1.0f;
    sample.kind = PointerKind::Mouse;
    sample.device = PointerDevice::Mouse;
    sample.phase = phase;
    sample.buttons = buttons;
    return sample;
}

} // namespace cumadh::input
