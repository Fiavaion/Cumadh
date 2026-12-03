#include "remesh/symmetry_cut.h"

#include <cmath>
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

} // namespace

Mesh cutAtPlane(const Mesh& tri, const MirrorPlane& plane, float snap) {
    const uint32_t n = tri.vertexCount();
    const bool withFreeze = !tri.freeze.empty();
    std::vector<float> d(n);
    Mesh out;
    out.positions = tri.positions;
    if (withFreeze) {
        out.freeze = tri.freeze;
    }
    for (uint32_t v = 0; v < n; ++v) {
        d[v] = plane.signedDistance(tri.positions[v]);
        if (std::fabs(d[v]) <= snap) {
            d[v] = 0.0f;
            out.positions[v] = plane.project(tri.positions[v]);
        }
    }
    // The point where the plane crosses edge (a, b), made once per edge.
    std::unordered_map<uint64_t, uint32_t> crossings;
    const auto crossing = [&](uint32_t a, uint32_t b) {
        const auto [it, added] = crossings.try_emplace(edgeKey(a, b), out.vertexCount());
        if (added) {
            const uint32_t lo = std::min(a, b); // the same point whichever face asks first
            const uint32_t hi = std::max(a, b);
            const float t = d[lo] / (d[lo] - d[hi]);
            out.positions.push_back(
                plane.project(out.positions[lo] + (out.positions[hi] - out.positions[lo]) * t));
            if (withFreeze) {
                out.freeze.push_back(out.freeze[lo] + (out.freeze[hi] - out.freeze[lo]) * t);
            }
        }
        return it->second;
    };
    std::vector<uint32_t> polygon;
    for (uint32_t f = 0; f < tri.faceCount(); ++f) {
        const std::span<const uint32_t> v = tri.faceVertices(f);
        polygon.clear();
        bool positive = false;
        for (std::size_t k = 0; k < v.size(); ++k) {
            const uint32_t a = v[k];
            const uint32_t b = v[(k + 1) % v.size()];
            if (d[a] >= 0.0f) {
                polygon.push_back(a);
                positive = positive || d[a] > 0.0f;
            }
            if ((d[a] > 0.0f && d[b] < 0.0f) || (d[a] < 0.0f && d[b] > 0.0f)) {
                polygon.push_back(crossing(a, b));
            }
        }
        if (!positive || polygon.size() < 3) {
            continue; // wholly on the negative side, or only touching the plane
        }
        for (std::size_t k = 1; k + 1 < polygon.size(); ++k) {
            out.addFace({polygon[0], polygon[k], polygon[k + 1]});
        }
    }
    // Drop the vertices no kept face uses.
    std::vector<uint32_t> remap(out.vertexCount(), 0xffffffffu);
    for (const uint32_t v : out.corners) {
        remap[v] = 0;
    }
    std::vector<Vec3> positions;
    std::vector<float> freeze;
    for (uint32_t v = 0; v < out.vertexCount(); ++v) {
        if (remap[v] == 0) {
            remap[v] = static_cast<uint32_t>(positions.size());
            positions.push_back(out.positions[v]);
            if (withFreeze) {
                freeze.push_back(out.freeze[v]);
            }
        }
    }
    for (uint32_t& v : out.corners) {
        v = remap[v];
    }
    out.positions = std::move(positions);
    out.freeze = std::move(freeze);
    return out;
}

namespace {

// Per vertex of `mesh`: whether it is on an open border, an edge only one face uses.
std::vector<uint8_t> openBorder(const Mesh& mesh) {
    std::unordered_map<uint64_t, uint32_t> edgeFaces;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t k = 0; k < v.size(); ++k) {
            ++edgeFaces[edgeKey(v[k], v[(k + 1) % v.size()])];
        }
    }
    std::vector<uint8_t> border(mesh.vertexCount(), 0);
    for (const auto& [key, count] : edgeFaces) {
        if (count == 1) {
            border[static_cast<uint32_t>(key >> 32)] = 1;
            border[static_cast<uint32_t>(key & 0xffffffffu)] = 1;
        }
    }
    return border;
}

} // namespace

bool hasSeam(const Mesh& mesh, const MirrorPlane& plane, float snap) {
    const std::vector<uint8_t> border = openBorder(mesh);
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        if (border[v] && std::fabs(plane.signedDistance(mesh.positions[v])) <= snap) {
            return true;
        }
    }
    return false;
}

uint64_t mirrorAndWeld(Mesh& half, const MirrorPlane& plane, float snap) {
    const uint32_t n = half.vertexCount();
    const std::vector<uint8_t> border = openBorder(half);
    // Border vertices near the plane go onto it and are shared; every other vertex gets a
    // mirror copy.
    std::vector<uint32_t> mirror(n);
    uint64_t unwelded = 0;
    const uint32_t firstCopy = n;
    uint32_t next = firstCopy;
    for (uint32_t v = 0; v < n; ++v) {
        const float d = plane.signedDistance(half.positions[v]);
        if (border[v] && std::fabs(d) <= snap) {
            half.positions[v] = plane.project(half.positions[v]);
            mirror[v] = v;
        } else {
            unwelded += border[v] ? 1 : 0;
            mirror[v] = next++;
        }
    }
    half.positions.resize(next);
    if (!half.freeze.empty()) {
        half.freeze.resize(next);
    }
    for (uint32_t v = 0; v < n; ++v) {
        if (mirror[v] != v) {
            half.positions[mirror[v]] = plane.reflect(half.positions[v]);
            if (!half.freeze.empty()) {
                half.freeze[mirror[v]] = half.freeze[v];
            }
        }
    }
    const uint32_t faces = half.faceCount();
    std::vector<uint32_t> reversed;
    for (uint32_t f = 0; f < faces; ++f) {
        const std::span<const uint32_t> v = half.faceVertices(f);
        reversed.assign(v.rbegin(), v.rend());
        for (uint32_t& corner : reversed) {
            corner = mirror[corner];
        }
        half.addFace(reversed);
    }
    return unwelded;
}

} // namespace cumadh::remesh
