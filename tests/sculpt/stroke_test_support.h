#pragma once

// Pointer strokes for the stroke sampler tests, and printing of dabs for failed CHECKs.

#include "core/input/pointer_sample.h"
#include "sculpt/stroke_sampler.h"
#include "test_printers.h"

#include <catch2/catch_tostring.hpp>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

template <>
struct Catch::StringMaker<cumadh::sculpt::Dab> {
    static std::string convert(const cumadh::sculpt::Dab& d) {
        return "Dab{pos " + StringMaker<cumadh::Vec2>::convert(d.position) + ", r " +
               StringMaker<float>::convert(d.radius) + ", s " + StringMaker<float>::convert(d.strength) +
               ", p " + StringMaker<float>::convert(d.pressure) + ", dir " +
               StringMaker<cumadh::Vec2>::convert(d.direction) + "}";
    }
};

namespace cumadh::sculpt::test {

inline input::PointerSample penSample(double time, float x, float y, float pressure, float tiltX = 0.0f,
                                      float tiltY = 0.0f) {
    input::PointerSample sample;
    sample.timeSeconds = time;
    sample.position = {x, y};
    sample.pressure = pressure;
    sample.tiltX = tiltX;
    sample.tiltY = tiltY;
    sample.kind = input::PointerKind::Pen;
    sample.device = input::PointerDevice::Stylus;
    sample.phase = input::PointerPhase::Move;
    sample.buttons = 1;
    return sample;
}

// A straight mouse drag (pressure 1) from `from` to `to`, a sample every `stepPx`
// pixels plus one exactly on `to`, 1 ms apart.
inline std::vector<input::PointerSample> straightDrag(Vec2 from, Vec2 to, float stepPx) {
    std::vector<input::PointerSample> samples;
    const float distance = length(to - from);
    const int steps = static_cast<int>(std::floor(distance / stepPx));
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) * stepPx / distance;
        samples.push_back(
            input::mouseSample(i * 0.001, from + (to - from) * t, input::PointerPhase::Move, 1));
    }
    if (samples.back().position != to) {
        samples.push_back(input::mouseSample((steps + 1) * 0.001, to, input::PointerPhase::Move, 1));
    }
    return samples;
}

// Feeds the samples one at a time, as the StrokeWorker will, collecting what each call
// emits.
inline std::vector<Dab> sampleIncrementally(const std::vector<input::PointerSample>& samples,
                                            const BrushPreset& preset) {
    StrokeSampler sampler(preset);
    std::vector<Dab> dabs;
    for (const input::PointerSample& sample : samples) {
        std::vector<Dab> emitted;
        sampler.add(sample, emitted);
        dabs.insert(dabs.end(), emitted.begin(), emitted.end());
    }
    sampler.finish(dabs);
    return dabs;
}

// A deterministic pseudo-random number in [-1, 1] (a 32-bit LCG), so jitter tests do
// not depend on the standard library's generators.
class Jitter {
  public:
    explicit Jitter(uint32_t seed) : m_state(seed) {}
    float next() {
        m_state = m_state * 1664525u + 1013904223u;
        return static_cast<float>(m_state >> 8) / static_cast<float>(1u << 23) - 1.0f;
    }

  private:
    uint32_t m_state;
};

} // namespace cumadh::sculpt::test
