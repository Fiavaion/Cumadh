#include "remesh/guide_field.h"

#include "core/mesh/edges.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cumadh::remesh {
namespace {

constexpr double kDegreesPerRadian = 57.29577951308232;

// The parameter of the point of segment (a, b) nearest p, in [0, 1].
float nearestOnSegment(Vec3 p, Vec3 a, Vec3 b) {
    const Vec3 ab = b - a;
    const float squared = dot(ab, ab);
    return squared > 0.0f ? std::clamp(dot(p - a, ab) / squared, 0.0f, 1.0f) : 0.0f;
}

} // namespace

float guideWeight(float distance, float band, float reach) {
    if (distance <= band) {
        return 1.0f;
    }
    if (distance >= reach || reach <= band) {
        return 0.0f;
    }
    const float x = 1.0f - (distance - band) / (reach - band);
    return x * x * (3.0f - 2.0f * x);
}

GuideField::GuideField(const std::vector<std::vector<Vec3>>& curves, float reach) : m_reach(reach) {
    if (!(reach > 0.0f)) {
        return;
    }
    for (const std::vector<Vec3>& curve : curves) {
        for (std::size_t i = 0; i + 1 < curve.size(); ++i) {
            // Pieces no longer than the reach, so each lands in a few cells.
            const Vec3 a = curve[i];
            const Vec3 b = curve[i + 1];
            const float span = length(b - a);
            if (!(span > 0.0f)) {
                continue;
            }
            const auto pieces = static_cast<int>(std::min(1024.0f, std::ceil(span / reach)));
            for (int k = 0; k < pieces; ++k) {
                const float from = static_cast<float>(k) / static_cast<float>(pieces);
                const float to = static_cast<float>(k + 1) / static_cast<float>(pieces);
                m_segments.push_back({a + (b - a) * from, a + (b - a) * to});
            }
        }
    }
    for (uint32_t s = 0; s < m_segments.size(); ++s) {
        const Segment& segment = m_segments[s];
        const Vec3 low{std::min(segment.a.x, segment.b.x) - reach, std::min(segment.a.y, segment.b.y) - reach,
                       std::min(segment.a.z, segment.b.z) - reach};
        const Vec3 high{std::max(segment.a.x, segment.b.x) + reach,
                        std::max(segment.a.y, segment.b.y) + reach,
                        std::max(segment.a.z, segment.b.z) + reach};
        for (int64_t x = cellOf(low.x); x <= cellOf(high.x); ++x) {
            for (int64_t y = cellOf(low.y); y <= cellOf(high.y); ++y) {
                for (int64_t z = cellOf(low.z); z <= cellOf(high.z); ++z) {
                    m_cells[cellKey(x, y, z)].push_back(s);
                }
            }
        }
    }
}

int64_t GuideField::cellOf(float coordinate) const {
    return static_cast<int64_t>(std::floor(coordinate / m_reach));
}

uint64_t GuideField::cellKey(int64_t x, int64_t y, int64_t z) const {
    // 21 bits a coordinate: a mesh spans far fewer cells than 2^21 a side.
    const auto bits = [](int64_t c) { return static_cast<uint64_t>(c + (int64_t{1} << 20)) & 0x1fffffu; };
    return (bits(x) << 42) | (bits(y) << 21) | bits(z);
}

GuideField::Nearest GuideField::nearest(Vec3 p) const {
    Nearest best;
    if (m_segments.empty()) {
        return best;
    }
    const auto cell = m_cells.find(cellKey(cellOf(p.x), cellOf(p.y), cellOf(p.z)));
    if (cell == m_cells.end()) {
        return best;
    }
    float bestSquared = m_reach * m_reach;
    for (const uint32_t s : cell->second) {
        const Segment& segment = m_segments[s];
        const Vec3 q = segment.a + (segment.b - segment.a) * nearestOnSegment(p, segment.a, segment.b);
        const Vec3 d = q - p;
        const float squared = dot(d, d);
        if (squared <= bestSquared) {
            bestSquared = squared;
            best.found = true;
            best.tangent = normalize(segment.b - segment.a);
        }
    }
    best.distance = best.found ? std::sqrt(bestSquared) : 0.0f;
    return best;
}

GuideAlignment measureGuideAlignment(const Mesh& mesh, const GuideField& field, float band) {
    GuideAlignment result;
    double sum = 0.0;
    std::size_t aligned = 0;
    for (const Edge& edge : uniqueEdges(mesh)) {
        const Vec3 a = mesh.positions[edge.v0];
        const Vec3 b = mesh.positions[edge.v1];
        const GuideField::Nearest closest = field.nearest((a + b) * 0.5f);
        const Vec3 direction = normalize(b - a);
        if (!closest.found || closest.distance > band || direction == Vec3{}) {
            continue;
        }
        const double cosine = std::min(1.0, static_cast<double>(std::abs(dot(direction, closest.tangent))));
        const double angle = std::acos(cosine) * kDegreesPerRadian; // 0..90
        const double folded = std::min(angle, 90.0 - angle);        // along or across: 0
        sum += folded;
        aligned += folded <= 15.0 ? 1 : 0;
        ++result.edges;
    }
    if (result.edges > 0) {
        result.meanDegrees = sum / static_cast<double>(result.edges);
        result.alignedShare = static_cast<double>(aligned) / static_cast<double>(result.edges);
    }
    return result;
}

} // namespace cumadh::remesh
