#include "core/input/input_recorder.h"

#include <algorithm>

namespace cumadh::input {

InputRecorder::InputRecorder(std::size_t capacity) : m_ring(std::max<std::size_t>(capacity, 1)) {}

void InputRecorder::record(const PointerSample& sample) {
    m_ring[m_next] = normalized(sample);
    m_next = (m_next + 1) % m_ring.size();
    m_size = std::min(m_size + 1, m_ring.size());
    ++m_total;
}

void InputRecorder::clear() {
    m_next = 0;
    m_size = 0;
    m_total = 0;
}

const PointerSample& InputRecorder::at(std::size_t index) const {
    // The oldest retained sample sits m_size slots behind the write position.
    const std::size_t oldest = (m_next + m_ring.size() - m_size) % m_ring.size();
    return m_ring[(oldest + index) % m_ring.size()];
}

double InputRecorder::eventRate(double windowSeconds) const {
    if (m_size < 2) {
        return 0.0;
    }
    const double end = latest().timeSeconds;
    std::size_t first = m_size - 1;
    while (first > 0 && end - at(first - 1).timeSeconds <= windowSeconds) {
        --first;
    }
    const std::size_t count = m_size - first;
    const double span = end - at(first).timeSeconds;
    if (count < 2 || span <= 0.0) {
        return 0.0;
    }
    return static_cast<double>(count - 1) / span;
}

} // namespace cumadh::input
