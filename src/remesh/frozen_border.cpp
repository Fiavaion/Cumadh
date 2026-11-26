#include "remesh/frozen_border.h"

#include "remesh/vertex_smoothing.h"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cumadh::remesh {
namespace {

uint64_t edgeKey(uint32_t a, uint32_t b) {
    if (a > b) {
        std::swap(a, b);
    }
    return (static_cast<uint64_t>(a) << 32) | b;
}
uint32_t lowOf(uint64_t key) { return static_cast<uint32_t>(key >> 32); }
uint32_t highOf(uint64_t key) { return static_cast<uint32_t>(key & 0xffffffffu); }

// A crossing nearer than this share of an edge to one end moves to that end instead, so
// the cut leaves no slivers.
constexpr float kSnapShare = 0.1f;

} // namespace

FrozenBorder frozenBorder(const Mesh& tri, uint32_t targetFaces) {
    FrozenBorder out;
    out.mesh = tri;
    if (tri.freeze.empty()) {
        return out;
    }
    const QuadScale scale = quadScale(tri, targetFaces);
    const float reach = 0.5f * scale.side;

    // The unique edges (for the snap below).
    std::vector<uint64_t> edges;
    edges.reserve(tri.corners.size());
    for (uint32_t f = 0; f < tri.faceCount(); ++f) {
        const std::span<const uint32_t> v = tri.faceVertices(f);
        for (std::size_t k = 0; k < v.size(); ++k) {
            edges.push_back(edgeKey(v[k], v[(k + 1) % v.size()]));
        }
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());

    // The smoothed mask, minus a half: the border is where it changes sign.
    std::vector<float> s = smoothVertexValues(tri, tri.freeze, scale.passes);
    bool positive = false;
    bool negative = false;
    for (float& value : s) {
        value -= 0.5f;
        positive = positive || value > 0.0f;
        negative = negative || value < 0.0f;
    }
    if (!positive || !negative) {
        return out; // all frozen or all free: no border
    }
    for (const uint64_t e : edges) {
        const uint32_t a = lowOf(e);
        const uint32_t b = highOf(e);
        if ((s[a] > 0.0f && s[b] < 0.0f) || (s[a] < 0.0f && s[b] > 0.0f)) {
            const float t = s[a] / (s[a] - s[b]);
            if (t < kSnapShare) {
                s[a] = 0.0f;
            } else if (t > 1.0f - kSnapShare) {
                s[b] = 0.0f;
            }
        }
    }

    // The cut. New vertices where the contour crosses an edge, made once per edge.
    Mesh& mesh = out.mesh;
    mesh.faces.clear();
    mesh.corners.clear();
    std::unordered_map<uint64_t, uint32_t> crossings;
    const auto crossing = [&](uint32_t a, uint32_t b) {
        const auto [it, added] = crossings.try_emplace(edgeKey(a, b), mesh.vertexCount());
        if (added) {
            const uint32_t lo = std::min(a, b);
            const uint32_t hi = std::max(a, b);
            const float t = s[lo] / (s[lo] - s[hi]);
            const Vec3 p = mesh.positions[lo] + (mesh.positions[hi] - mesh.positions[lo]) * t;
            const float mask = mesh.freeze[lo] + (mesh.freeze[hi] - mesh.freeze[lo]) * t;
            mesh.positions.push_back(p);
            mesh.freeze.push_back(mask);
        }
        return it->second;
    };
    std::vector<uint64_t> border;
    // An edge with both ends on the contour is on the border if it has a face on each side.
    std::unordered_map<uint64_t, uint8_t> sides; // bit 0: a positive face, bit 1: a negative one
    std::vector<uint32_t> plus;
    std::vector<uint32_t> minus;
    std::vector<uint32_t> onContour;
    for (uint32_t f = 0; f < tri.faceCount(); ++f) {
        const std::span<const uint32_t> v = tri.faceVertices(f);
        plus.clear();
        minus.clear();
        onContour.clear();
        bool crosses = false;
        bool anyPlus = false;
        bool anyMinus = false;
        for (std::size_t k = 0; k < v.size(); ++k) {
            const uint32_t a = v[k];
            const uint32_t b = v[(k + 1) % v.size()];
            if (s[a] >= 0.0f) {
                plus.push_back(a);
            }
            if (s[a] <= 0.0f) {
                minus.push_back(a);
            }
            if (s[a] == 0.0f) {
                onContour.push_back(a);
            }
            anyPlus = anyPlus || s[a] > 0.0f;
            anyMinus = anyMinus || s[a] < 0.0f;
            if ((s[a] > 0.0f && s[b] < 0.0f) || (s[a] < 0.0f && s[b] > 0.0f)) {
                const uint32_t c = crossing(a, b);
                plus.push_back(c);
                minus.push_back(c);
                onContour.push_back(c);
                crosses = true;
            }
        }
        if (!crosses) {
            mesh.addFace(v);
            for (std::size_t k = 0; k < v.size(); ++k) {
                const uint32_t a = v[k];
                const uint32_t b = v[(k + 1) % v.size()];
                if (s[a] == 0.0f && s[b] == 0.0f && (anyPlus || anyMinus)) {
                    sides[edgeKey(a, b)] |= anyPlus ? 1 : 2;
                }
            }
            continue;
        }
        for (const std::vector<uint32_t>* part : {&plus, &minus}) {
            for (std::size_t k = 1; k + 1 < part->size(); ++k) {
                mesh.addFace({(*part)[0], (*part)[k], (*part)[k + 1]});
            }
        }
        if (onContour.size() == 2 && onContour[0] != onContour[1]) {
            border.push_back(edgeKey(onContour[0], onContour[1]));
        }
    }
    for (const auto& [key, side] : sides) {
        if (side == 3) {
            border.push_back(key);
        }
    }
    std::sort(border.begin(), border.end());
    border.erase(std::unique(border.begin(), border.end()), border.end());

    // Each border vertex's field direction runs across `reach` of the border's arc each way
    // (the chord between the points that far along it): a single short edge's direction
    // wobbles with what the smoothing left of the staircase, and QuadriFlow's position
    // constraint is a line along that direction, so a lattice point half a quad along a
    // tilted line lands off the border.
    std::unordered_map<uint32_t, std::vector<uint32_t>> links;
    for (const uint64_t key : border) {
        out.constraints.featureEdges.push_back({lowOf(key), highOf(key)});
        links[lowOf(key)].push_back(highOf(key));
        links[highOf(key)].push_back(lowOf(key));
    }
    // The point `reach` along the border from `v`, leaving it towards `first`.
    const auto walk = [&](uint32_t v, uint32_t first) {
        uint32_t previous = v;
        uint32_t current = first;
        float travelled = length(mesh.positions[first] - mesh.positions[v]);
        while (travelled < reach) {
            const auto found = links.find(current);
            if (found == links.end() || found->second.size() != 2) {
                break; // an end or a junction of the border
            }
            const uint32_t next = found->second[0] == previous ? found->second[1] : found->second[0];
            if (next == v) {
                break; // round a short closed loop
            }
            travelled += length(mesh.positions[next] - mesh.positions[current]);
            previous = current;
            current = next;
        }
        return mesh.positions[current];
    };
    std::vector<uint32_t> vertices;
    vertices.reserve(links.size());
    for (const auto& [v, linked] : links) {
        vertices.push_back(v);
    }
    std::sort(vertices.begin(), vertices.end()); // the map's order is the standard library's
    for (const uint32_t v : vertices) {
        const std::vector<uint32_t>& linked = links[v];
        const Vec3 p = mesh.positions[v];
        if (linked.size() == 2) {
            const Vec3 ahead = walk(v, linked[0]);
            const Vec3 behind = walk(v, linked[1]);
            out.constraints.directions.push_back({v, ahead - behind, 1.0f});
            out.constraints.positions.push_back({v, (ahead + p + behind) / 3.0f, 1.0f});
        } else {
            out.constraints.directions.push_back({v, mesh.positions[linked[0]] - p, 1.0f});
            out.constraints.positions.push_back({v, p, 1.0f});
        }
    }
    return out;
}

} // namespace cumadh::remesh
