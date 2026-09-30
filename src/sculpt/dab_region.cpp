#include "sculpt/dab_region.h"

#include "core/bvh/level_bvh.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"

#include <algorithm>

namespace cre::sculpt {

uint32_t DabRegion::indexOf(uint32_t v) const {
    const uint64_t key = uint64_t{v} << 32;
    const auto it = std::lower_bound(m_byVertex.begin(), m_byVertex.end(), key);
    return static_cast<uint32_t>(*it & 0xffffffffu);
}

void DabRegion::scan(const Mesh& level, const LevelBvh& bvh, std::span<const uint32_t> vertices,
                     bool withNeighbours, bool withVertexNormals) {
    m_normal = Vec3{};
    m_position = Vec3{};
    m_facesScanned = 0;
    m_mean.clear();
    m_vertexNormal.clear();
    const std::size_t words = (level.positions.size() + 63) / 64;
    if (m_inDab.size() != words) {
        m_inDab.assign(words, 0);
    }
    if (m_leafSeen.size() != bvh.leaves().size()) {
        m_leafSeen.assign(bvh.leaves().size(), 0);
    }

    // The dab's vertices, their leaves and those leaves' neighbours. m_leafSeen: 1 = to
    // scan, 2 = to scan and its neighbours added.
    m_leaves.clear();
    const auto addLeaf = [this](uint32_t leaf) {
        if (m_leafSeen[leaf] == 0) {
            m_leafSeen[leaf] = 1;
            m_leaves.push_back(leaf);
        }
    };
    m_byVertex.clear();
    for (uint32_t i = 0; i < vertices.size(); ++i) {
        const uint32_t v = vertices[i];
        m_inDab[v / 64] |= uint64_t{1} << (v % 64);
        m_byVertex.push_back((uint64_t{v} << 32) | i);
        const uint32_t leaf = bvh.leafOfVertex(v);
        if (leaf != LevelBvh::kNoIndex && m_leafSeen[leaf] != 2) {
            addLeaf(leaf);
            m_leafSeen[leaf] = 2;
            for (const uint32_t neighbour : bvh.neighbours(leaf)) {
                addLeaf(neighbour);
            }
        }
    }
    std::sort(m_byVertex.begin(), m_byVertex.end());
    std::sort(m_leaves.begin(), m_leaves.end());
    if (withNeighbours) {
        m_sum.assign(vertices.size(), Vec3{});
        m_count.assign(vertices.size(), 0);
    }
    if (withVertexNormals) {
        m_vertexNormal.assign(vertices.size(), Vec3{});
    }

    const auto inDab = [this](uint32_t v) { return (m_inDab[v / 64] >> (v % 64) & 1u) != 0; };
    Vec3 normal;
    Vec3 weightedCentroids; // sum of centroid x twice the area
    float twiceArea = 0.0f;
    for (const uint32_t leaf : m_leaves) {
        const LevelBvh::Leaf& range = bvh.leaves()[leaf];
        for (uint32_t rank = range.rankBegin; rank < range.rankEnd; ++rank) {
            const FaceRun run = bvh.faceRun(rank);
            for (uint32_t face = run.first; face < run.first + run.count; ++face) {
                const std::span<const uint32_t> corners = level.faceVertices(face);
                ++m_facesScanned;
                bool touches = false;
                for (const uint32_t v : corners) {
                    touches = touches || inDab(v);
                }
                if (!touches) {
                    continue;
                }
                const Vec3 faceNormal = polygonNormalTimesTwoArea(level, face);
                normal += faceNormal;
                const float faceArea = length(faceNormal);
                Vec3 centroid;
                for (const uint32_t v : corners) {
                    centroid += level.positions[v];
                }
                weightedCentroids += centroid * (faceArea / static_cast<float>(corners.size()));
                twiceArea += faceArea;
                if (withVertexNormals) {
                    for (const uint32_t v : corners) {
                        if (inDab(v)) {
                            m_vertexNormal[indexOf(v)] += faceNormal;
                        }
                    }
                }
                if (!withNeighbours) {
                    continue;
                }
                const std::size_t n = corners.size();
                for (std::size_t c = 0; c < n; ++c) {
                    const uint32_t a = corners[c];
                    const uint32_t b = corners[(c + 1) % n];
                    if (a == b) {
                        continue; // a degenerate corner pair is no edge
                    }
                    if (inDab(a)) {
                        const uint32_t i = indexOf(a);
                        m_sum[i] += level.positions[b];
                        ++m_count[i];
                    }
                    if (inDab(b)) {
                        const uint32_t i = indexOf(b);
                        m_sum[i] += level.positions[a];
                        ++m_count[i];
                    }
                }
            }
        }
    }
    m_normal = normalize(normal);
    if (twiceArea > 0.0f) {
        m_position = weightedCentroids / twiceArea;
    } else if (!vertices.empty()) {
        for (const uint32_t v : vertices) {
            m_position += level.positions[v];
        }
        m_position = m_position / static_cast<float>(vertices.size());
    }
    for (Vec3& n : m_vertexNormal) {
        n = normalize(n);
    }

    if (withNeighbours) {
        m_mean.resize(vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            m_mean[i] =
                m_count[i] > 0 ? m_sum[i] / static_cast<float>(m_count[i]) : level.positions[vertices[i]];
        }
    }

    // Leave the scratch arrays clear for the next dab.
    for (const uint32_t v : vertices) {
        m_inDab[v / 64] = 0;
    }
    for (const uint32_t leaf : m_leaves) {
        m_leafSeen[leaf] = 0;
    }
}

} // namespace cre::sculpt
