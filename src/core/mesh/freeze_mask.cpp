#include "core/mesh/freeze_mask.h"

#include "core/math/bounds.h"
#include "core/mesh/normals.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace cumadh {
namespace {

// The current mask as a full array (all zero for a mesh without one).
std::vector<float> currentMask(const Mesh& mesh) {
    if (mesh.freeze.size() == mesh.positions.size()) {
        return mesh.freeze;
    }
    return std::vector<float>(mesh.positions.size(), 0.0f);
}

} // namespace

std::vector<float> invertedFreeze(const Mesh& mesh) {
    std::vector<float> mask = currentMask(mesh);
    for (float& value : mask) {
        value = 1.0f - value;
    }
    return mask;
}

std::vector<float> relativeCurvature(const Mesh& mesh) {
    const std::size_t count = mesh.positions.size();
    std::vector<float> curvature(count, 0.0f);
    if (count == 0) {
        return curvature;
    }
    // Per vertex: the sum of its neighbours (the corners before and after it in each of
    // its faces), the sum of those edges' lengths, and how many were added. Doubles, so
    // the sums of thousands of faces around a pole lose nothing.
    struct Umbrella {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;
        double length = 0.0;
        uint32_t count = 0;
    };
    std::vector<Umbrella> umbrella(count);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> corners = mesh.faceVertices(f);
        const std::size_t n = corners.size();
        for (std::size_t i = 0; i < n; ++i) {
            const uint32_t v = corners[i];
            const Vec3 p = mesh.positions[v];
            for (const uint32_t neighbour : {corners[(i + n - 1) % n], corners[(i + 1) % n]}) {
                const Vec3 q = mesh.positions[neighbour];
                Umbrella& u = umbrella[v];
                u.x += q.x;
                u.y += q.y;
                u.z += q.z;
                u.length += length(q - p);
                ++u.count;
            }
        }
    }
    const std::vector<Vec3> normals = computeVertexNormals(mesh);
    const Aabb bounds = boundsOf(mesh.positions);
    const Vec3 centre = bounds.center();
    double radius = 0.0;
    for (const Vec3& p : mesh.positions) {
        radius = std::max(radius, static_cast<double>(length(p - centre)));
    }
    for (std::size_t v = 0; v < count; ++v) {
        const Umbrella& u = umbrella[v];
        if (u.count == 0) {
            continue;
        }
        const double edge = u.length / u.count;
        if (!(edge > 0.0)) {
            continue;
        }
        const Vec3 p = mesh.positions[v];
        const Vec3 n = normals[v];
        const double along =
            (u.x / u.count - p.x) * n.x + (u.y / u.count - p.y) * n.y + (u.z / u.count - p.z) * n.z;
        curvature[v] = static_cast<float>(2.0 * std::fabs(along) / (edge * edge) * radius);
    }
    return curvature;
}

std::vector<float> curvatureFreeze(const Mesh& mesh, float threshold) {
    std::vector<float> mask = currentMask(mesh);
    const std::vector<float> curvature = relativeCurvature(mesh);
    for (std::size_t v = 0; v < mask.size(); ++v) {
        if (curvature[v] >= threshold) {
            mask[v] = 1.0f;
        }
    }
    return mask;
}

std::vector<uint8_t> borderVertices(const Mesh& mesh) {
    // Every face edge as (smaller vertex, larger vertex), sorted: an edge listed once is
    // used by one face, so it lies on the border.
    std::vector<uint64_t> edges;
    edges.reserve(mesh.corners.size());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> corners = mesh.faceVertices(f);
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const uint32_t a = corners[i];
            const uint32_t b = corners[(i + 1) % corners.size()];
            if (a != b) {
                edges.push_back(uint64_t{std::min(a, b)} << 32 | std::max(a, b));
            }
        }
    }
    std::sort(edges.begin(), edges.end());
    std::vector<uint8_t> border(mesh.positions.size(), 0);
    for (std::size_t i = 0; i < edges.size();) {
        std::size_t end = i + 1;
        while (end < edges.size() && edges[end] == edges[i]) {
            ++end;
        }
        if (end - i == 1) {
            border[static_cast<uint32_t>(edges[i] >> 32)] = 1;
            border[static_cast<uint32_t>(edges[i] & 0xffffffffu)] = 1;
        }
        i = end;
    }
    return border;
}

std::vector<float> borderFreeze(const Mesh& mesh) {
    std::vector<float> mask = currentMask(mesh);
    const std::vector<uint8_t> border = borderVertices(mesh);
    for (std::size_t v = 0; v < mask.size(); ++v) {
        if (border[v] != 0) {
            mask[v] = 1.0f;
        }
    }
    return mask;
}

} // namespace cumadh
