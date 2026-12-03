#pragma once

// The pointer strokes the thumbnails are drawn with, in pixels of the thumbnail viewport
// (thumbnail_render.h): the same few paths for every brush, so the set reads as one family.

#include "core/input/pointer_sample.h"
#include "core/math/vec.h"
#include "thumbnail_render.h"

#include <cmath>
#include <numbers>
#include <vector>

namespace cumadh::thumbnails {

// A pen sample at `at` (fractions of the viewport), 5 ms after the previous one.
inline input::PointerSample penSample(int index, Vec2 at, float pressure) {
    input::PointerSample sample;
    sample.timeSeconds = 0.005 * index;
    sample.position = at * static_cast<float>(kViewportSide);
    sample.pressure = pressure;
    sample.kind = input::PointerKind::Pen;
    sample.device = input::PointerDevice::Stylus;
    sample.phase = input::PointerPhase::Move;
    sample.buttons = 1;
    return sample;
}

// From `from` to `to` (fractions of the viewport), bent sideways by `wave` x sin(2 pi t)
// (an S when non-zero), a sample every 3 pixels. `taper`: the pressure rises from 0.3 to 1
// and falls back, as a pen stroke does, so a brush with Strength on Pressure (the default,
// brush_preset.h) fades in and out; otherwise 1 throughout (a mouse drag).
inline std::vector<input::PointerSample> pathStroke(Vec2 from, Vec2 to, float wave, bool taper) {
    const Vec2 along = to - from;
    const float len = length(along);
    const Vec2 side{-along.y / len, along.x / len};
    const int count = static_cast<int>(len * static_cast<float>(kViewportSide) / 3.0f) + 1;
    std::vector<input::PointerSample> samples;
    for (int i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1);
        const Vec2 at = from + along * t + side * (wave * std::sin(2.0f * std::numbers::pi_v<float> * t));
        const float pressure = taper ? 0.3f + 0.7f * std::sin(std::numbers::pi_v<float> * t) : 1.0f;
        samples.push_back(penSample(i, at, pressure));
    }
    return samples;
}

// The usual stroke: an S from the lower left to the upper right of the tile.
inline std::vector<input::PointerSample> sCurveStroke() {
    return pathStroke({0.12f, 0.74f}, {0.88f, 0.26f}, 0.08f, true);
}

// A click: two samples on one point, full pressure.
inline std::vector<input::PointerSample> clickStroke(Vec2 at) {
    return {penSample(0, at, 1.0f), penSample(1, at, 1.0f)};
}

} // namespace cumadh::thumbnails
