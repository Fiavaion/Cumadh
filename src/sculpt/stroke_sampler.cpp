#include "sculpt/stroke_sampler.h"

#include <algorithm>
#include <cmath>

namespace cumadh::sculpt {

StrokeSampler::StrokeSampler(const BrushPreset& preset) : m_preset(preset) {
    const double halfWindow =
        std::round(std::max(0.0, static_cast<double>(preset.smoothing)) / kSmoothingStepPx);
    m_smoothingHalfWindow = static_cast<std::size_t>(halfWindow);
}

void StrokeSampler::add(const input::PointerSample& sample, std::vector<Dab>& out) {
    if (m_finished) {
        return;
    }
    const input::PointerSample s = input::normalized(sample);
    // A sample without a finite position or time cannot be placed on the path.
    if (!std::isfinite(s.position.x) || !std::isfinite(s.position.y) || !std::isfinite(s.timeSeconds)) {
        return;
    }
    StrokePoint point;
    point.x = s.position.x;
    point.y = s.position.y;
    point.timeSeconds = s.timeSeconds;
    point.pressure = s.pressure;
    point.tiltX = s.tiltX;
    point.tiltY = s.tiltY;
    steadyStage(point, out);
}

void StrokeSampler::finish(std::vector<Dab>& out) {
    if (m_finished) {
        return;
    }
    m_finished = true;

    if (m_smoothingHalfWindow > 0 && !m_evenPath.empty()) {
        // Close the even path with the true end of the stroke (it is usually less than a
        // step past the last even point), or give a stroke that never moved its one point.
        const StrokePoint& end = m_evenPath.last();
        if (m_even.empty()) {
            m_even.push_back(m_evenPath.first());
        } else if (std::hypot(end.x - m_even.back().x, end.y - m_even.back().y) >
                   ArcLengthResampler::kEndTolerancePx) {
            m_even.push_back(end);
        }
        // The remaining points, with the window shrunk to fit before the end.
        const std::size_t last = m_even.size() - 1;
        for (std::size_t i = m_smoothedCount; i <= last; ++i) {
            emitSmoothed(i, std::min({i, m_smoothingHalfWindow, last - i}), out);
        }
        m_smoothedCount = m_even.size();
    }

    // A stroke that never moved is a click: one dab at the press point.
    if (m_dabCount == 0 && !m_dabPath.empty()) {
        out.push_back(makeDab(m_dabPath.first()));
        ++m_dabCount;
    }
}

// 1. Steady stroke (MUDBOX_PARITY §3): the brush follows the pointer on a string.
void StrokeSampler::steadyStage(const StrokePoint& point, std::vector<Dab>& out) {
    const auto passOn = [this, &out](const StrokePoint& p) {
        if (m_smoothingHalfWindow > 0) {
            smoothingStage(p, out);
        } else {
            dabStage(p, out);
        }
    };

    if (!m_hasBrush || !m_preset.steadyStroke) {
        m_hasBrush = true;
        m_brush = point;
        passOn(m_brush);
        return;
    }
    const double dx = point.x - m_brush.x;
    const double dy = point.y - m_brush.y;
    const double distance = std::hypot(dx, dy);
    const double stringLength = m_preset.steadyStrokeDistance;
    if (distance <= stringLength) {
        return; // the string is slack: the brush stays put
    }
    // Pull the brush toward the pointer until it is exactly `stringLength` away. It takes the
    // pointer's pressure, tilt and time: those of the sample that moved it.
    const double keep = stringLength / distance;
    m_brush = point;
    m_brush.x = point.x - dx * keep;
    m_brush.y = point.y - dy * keep;
    passOn(m_brush);
}

// 2. Smoothing: resample to an even path, then a moving average along it.
void StrokeSampler::smoothingStage(const StrokePoint& point, std::vector<Dab>& out) {
    m_evenPath.add(point);
    StrokePoint even;
    while (m_evenPath.next(even)) {
        m_even.push_back(even);
        m_evenPath.advance(kSmoothingStepPx);
    }
    // Point i is final once the points up to i + halfWindow exist. Near the start the
    // window is shrunk to i either side, so the first point stays where it is.
    while (m_smoothedCount + m_smoothingHalfWindow < m_even.size()) {
        emitSmoothed(m_smoothedCount, std::min(m_smoothedCount, m_smoothingHalfWindow), out);
        ++m_smoothedCount;
    }
}

void StrokeSampler::emitSmoothed(std::size_t index, std::size_t halfWindow, std::vector<Dab>& out) {
    double sumX = 0.0;
    double sumY = 0.0;
    for (std::size_t i = index - halfWindow; i <= index + halfWindow; ++i) {
        sumX += m_even[i].x;
        sumY += m_even[i].y;
    }
    const double count = static_cast<double>(2 * halfWindow + 1);
    StrokePoint smoothed = m_even[index]; // pressure, tilt and time stay those of the point
    smoothed.x = sumX / count;
    smoothed.y = sumY / count;
    smoothed.directionX = 0.0;
    smoothed.directionY = 0.0;
    dabStage(smoothed, out);
}

// 3. Spacing: dabs along the path, spacing x radius apart.
void StrokeSampler::dabStage(const StrokePoint& point, std::vector<Dab>& out) {
    m_dabPath.add(point);
    StrokePoint placed;
    while (m_dabPath.next(placed)) {
        const Dab dab = makeDab(placed);
        out.push_back(dab);
        ++m_dabCount;
        // The product in float, so 10 % of 50 px is exactly 5 px (0.1f widened to double
        // first would give 5.0000000745 and drift a dab off a 1000 px stroke).
        // §5 Spacing: a stamp's own spacing replaces the brush's while it is in use.
        const float spacingPx = effectiveSpacing(m_preset) * dab.radius;
        m_dabPath.advance(std::max(static_cast<double>(spacingPx), kMinSpacingPx));
    }
}

// 4. Pressure mapping (MUDBOX_PARITY §3 "Strength on Pressure, Size on Pressure").
Dab StrokeSampler::makeDab(const StrokePoint& point) const {
    const float sizeFactor =
        m_preset.sizeOnPressure.enabled ? m_preset.sizeOnPressure.curve.evaluate(point.pressure) : 1.0f;
    const float strengthFactor = m_preset.strengthOnPressure.enabled
                                     ? m_preset.strengthOnPressure.curve.evaluate(point.pressure)
                                     : 1.0f;

    Dab dab;
    dab.position = {static_cast<float>(point.x), static_cast<float>(point.y)};
    dab.radius = m_preset.size * sizeFactor;
    dab.strength = m_preset.strength / 100.0f * strengthFactor;
    dab.pressure = point.pressure;
    dab.tiltX = point.tiltX;
    dab.tiltY = point.tiltY;
    dab.direction = {static_cast<float>(point.directionX), static_cast<float>(point.directionY)};
    dab.timeSeconds = point.timeSeconds;
    return dab;
}

std::vector<Dab> sampleStroke(std::span<const input::PointerSample> samples, const BrushPreset& preset) {
    StrokeSampler sampler(preset);
    std::vector<Dab> dabs;
    for (const input::PointerSample& sample : samples) {
        sampler.add(sample, dabs);
    }
    sampler.finish(dabs);
    return dabs;
}

} // namespace cumadh::sculpt
