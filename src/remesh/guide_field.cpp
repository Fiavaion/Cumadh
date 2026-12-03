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

std::vector<std::vector<Vec3>> smoothGuideCurves(const std::vector<std::vector<Vec3>>& curves,
                                                 float spacing) {
    constexpr int kPasses = 8; // each spreads a point's place about half a sample
    std::vector<std::vector<Vec3>> out;
    if (!(spacing > 0.0f)) {
        return out;
    }
    for (const std::vector<Vec3>& curve : curves) {
        if (curve.size() < 2) {
            continue;
        }
        std::vector<Vec3> points{curve.front()};
        float carried = 0.0f; // length since the last point kept
        for (std::size_t i = 0; i + 1 < curve.size(); ++i) {
            const Vec3 a = curve[i];
            const Vec3 b = curve[i + 1];
            const float span = length(b - a);
            if (!(span > 0.0f)) {
                continue;
            }
            float at = spacing - carried;
            for (; at <= span; at += spacing) {
                points.push_back(a + (b - a) * (at / span));
            }
            carried = span - (at - spacing);
        }
        const bool closed = curve.size() > 2 && length(curve.back() - curve.front()) <= spacing;
        if (closed) {
            if (points.size() > 1 && length(points.back() - points.front()) < 0.5f * spacing) {
                points.pop_back(); // the end lands on the start
            }
        } else if (length(points.back() - curve.back()) > 0.01f * spacing) {
            points.push_back(curve.back());
        }
        if (points.size() < 2) {
            continue;
        }
        const std::size_t n = points.size();
        for (int pass = 0; pass < kPasses && n > 2; ++pass) {
            std::vector<Vec3> next = points;
            for (std::size_t i = 0; i < n; ++i) {
                if (!closed && (i == 0 || i + 1 == n)) {
                    continue;
                }
                const Vec3 before = points[(i + n - 1) % n];
                const Vec3 after = points[(i + 1) % n];
                next[i] = points[i] * 0.5f + (before + after) * 0.25f;
            }
            points = std::move(next);
        }
        if (closed) {
            points.push_back(points.front());
        }
        out.push_back(std::move(points));
    }
    return out;
}

GuideField::GuideField(const std::vector<std::vector<Vec3>>& curves, float reach) : m_reach(reach) {
    if (!(reach > 0.0f)) {
        return;
    }
    for (const std::vector<Vec3>& curve : curves) {
        const auto index = static_cast<uint32_t>(m_strength.size());
        float strength = 0.0f;
        for (std::size_t i = 0; i + 1 < curve.size(); ++i) {
            strength += length(curve[i + 1] - curve[i]);
        }
        m_strength.push_back(strength);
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
                m_segments.push_back({a + (b - a) * from, a + (b - a) * to, index});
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

GuideField::Steer GuideField::steer(Vec3 p, float band) const {
    Steer result;
    if (m_segments.empty()) {
        return result;
    }
    const auto cell = m_cells.find(cellKey(cellOf(p.x), cellOf(p.y), cellOf(p.z)));
    if (cell == m_cells.end()) {
        return result;
    }
    // The nearest segment of each curve within the reach (few curves meet in one cell).
    struct Near {
        uint32_t curve;
        float squared;
        Vec3 tangent;
        float weight;
    };
    std::vector<Near> near;
    for (const uint32_t s : cell->second) {
        const Segment& segment = m_segments[s];
        const Vec3 q = segment.a + (segment.b - segment.a) * nearestOnSegment(p, segment.a, segment.b);
        const float squared = dot(q - p, q - p);
        if (squared > m_reach * m_reach) {
            continue;
        }
        auto it =
            std::find_if(near.begin(), near.end(), [&](const Near& n) { return n.curve == segment.curve; });
        if (it == near.end()) {
            near.push_back({segment.curve, squared, normalize(segment.b - segment.a), 0.0f});
        } else if (squared < it->squared) {
            it->squared = squared;
            it->tangent = normalize(segment.b - segment.a);
        }
    }
    for (Near& n : near) {
        n.weight = guideWeight(std::sqrt(n.squared), band, m_reach);
    }
    // Tangents at angle a cross far from along or across (more than kGuideCrossingDegrees from
    // both) when sin 2a exceeds sin (2 kGuideCrossingDegrees).
    const auto conflict = static_cast<float>(std::sin(2.0 * kGuideCrossingDegrees / kDegreesPerRadian));
    const auto stronger = [this](const Near& a, const Near& b) {
        return m_strength[a.curve] > m_strength[b.curve] ||
               (m_strength[a.curve] == m_strength[b.curve] && a.curve < b.curve);
    };
    for (const Near& n : near) {
        float weight = n.weight;
        for (const Near& other : near) {
            const float c = std::min(1.0f, std::abs(dot(n.tangent, other.tangent)));
            const float sinTwice = 2.0f * c * std::sqrt(1.0f - c * c);
            if (other.curve != n.curve && stronger(other, n) && sinTwice > conflict) {
                weight *= 1.0f - other.weight;
            }
        }
        if (weight > result.weight) {
            result.found = true;
            result.weight = weight;
            result.tangent = n.tangent;
        }
    }
    return result;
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
