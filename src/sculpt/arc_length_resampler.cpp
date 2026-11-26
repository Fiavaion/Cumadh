#include "sculpt/arc_length_resampler.h"

#include <algorithm>
#include <cmath>

namespace cumadh::sculpt {

void ArcLengthResampler::add(const StrokePoint& point) {
    if (!m_started) {
        m_started = true;
        m_first = point;
        m_start = point;
        m_end = point;
        m_length = 0.0;
        m_nextAt = 0.0;
        return;
    }
    // The next output's distance past the old segment's end carries into the new one.
    const double carried = m_nextAt - m_length;
    m_start = m_end;
    m_end = point;
    m_length = std::hypot(m_end.x - m_start.x, m_end.y - m_start.y);
    m_nextAt = carried;
}

bool ArcLengthResampler::next(StrokePoint& out) {
    // A zero-length segment has no direction; wait for the path to move.
    if (!m_started || m_length <= 0.0 || m_nextAt > m_length + kEndTolerancePx) {
        return false;
    }
    const double t = std::min(m_nextAt / m_length, 1.0);
    const auto mixD = [t](double a, double b) { return a + (b - a) * t; };
    const auto mixF = [t](float a, float b) {
        return static_cast<float>(static_cast<double>(a) + (static_cast<double>(b) - a) * t);
    };
    out.x = mixD(m_start.x, m_end.x);
    out.y = mixD(m_start.y, m_end.y);
    out.timeSeconds = mixD(m_start.timeSeconds, m_end.timeSeconds);
    out.pressure = mixF(m_start.pressure, m_end.pressure);
    out.tiltX = mixF(m_start.tiltX, m_end.tiltX);
    out.tiltY = mixF(m_start.tiltY, m_end.tiltY);
    out.directionX = (m_end.x - m_start.x) / m_length;
    out.directionY = (m_end.y - m_start.y) / m_length;
    return true;
}

void ArcLengthResampler::advance(double spacing) { m_nextAt += spacing; }

} // namespace cumadh::sculpt
