#include "sculpt/frozen_filter.h"

#include <cstddef>

namespace cumadh::sculpt {

void WriteFilter::keepWeighted(std::span<const uint32_t> vertices, std::span<const Vec3> positions,
                               std::span<const float> weights) {
    std::size_t first = 0; // the first vertex left out
    while (first < vertices.size() && weights[first] != 0.0f) {
        ++first;
    }
    if (first == vertices.size()) {
        m_vertexSpan = vertices;
        m_positionSpan = positions;
        return;
    }
    m_vertices.assign(vertices.begin(), vertices.begin() + static_cast<std::ptrdiff_t>(first));
    m_positions.assign(positions.begin(), positions.begin() + static_cast<std::ptrdiff_t>(first));
    for (std::size_t i = first + 1; i < vertices.size(); ++i) {
        if (weights[i] != 0.0f) {
            m_vertices.push_back(vertices[i]);
            m_positions.push_back(positions[i]);
        }
    }
    m_vertexSpan = m_vertices;
    m_positionSpan = m_positions;
}

} // namespace cumadh::sculpt
