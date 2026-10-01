#include "sculpt/frozen_filter.h"

namespace cre::sculpt {

void FrozenFilter::keepUnfrozen(const Mesh& level, std::span<const uint32_t> vertices,
                                std::span<const Vec3> positions) {
    if (level.freeze.empty()) {
        m_vertexSpan = vertices;
        m_positionSpan = positions;
        return;
    }
    m_vertices.clear();
    m_positions.clear();
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        if (freezeAt(level, vertices[i]) < 1.0f) {
            m_vertices.push_back(vertices[i]);
            m_positions.push_back(positions[i]);
        }
    }
    m_vertexSpan = m_vertices;
    m_positionSpan = m_positions;
}

} // namespace cre::sculpt
