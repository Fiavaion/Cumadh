#pragma once

// Test meshes for the BVH and partial re-smoothing tests: closed and open, regular and
// extraordinary vertices, triangles, quads and pentagons, and one non-manifold edge.

#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace cumadh::test {

// An open, wavy grid patch of n x n cells (n >= 4) over [-1, 1]^2: mostly quads, every
// fifth cell split into two triangles, and the two cells either side of one interior
// edge sharing an extra vertex on it, which makes both pentagons. Its border has
// boundary vertices and four corners.
inline Mesh makeMixedPatch(uint32_t n) {
    Mesh mesh;
    const auto index = [n](uint32_t i, uint32_t j) { return j * (n + 1) + i; };
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(n);
            const float y = -1.0f + 2.0f * static_cast<float>(j) / static_cast<float>(n);
            mesh.positions.push_back({x, y, 0.2f * std::sin(3.0f * x) * std::cos(2.0f * y)});
        }
    }
    // The pentagons: cells (1, 1) and (2, 1) share the edge from (2, 1) to (2, 2).
    const auto middle = static_cast<uint32_t>(mesh.positions.size());
    mesh.positions.push_back((mesh.positions[index(2, 1)] + mesh.positions[index(2, 2)]) * 0.5f +
                             Vec3{0.02f, 0.0f, 0.05f});
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t a = index(i, j);
            const uint32_t b = index(i + 1, j);
            const uint32_t c = index(i + 1, j + 1);
            const uint32_t d = index(i, j + 1);
            if (j == 1 && i == 1) {
                mesh.addFace({a, b, middle, c, d});
            } else if (j == 1 && i == 2) {
                mesh.addFace({a, b, c, d, middle});
            } else if ((i + 2 * j) % 5 == 0) {
                mesh.addFace({a, b, c});
                mesh.addFace({a, c, d});
            } else {
                mesh.addFace({a, b, c, d});
            }
        }
    }
    return mesh;
}

// The grid vertex (i, j) of makeMixedPatch(n).
inline uint32_t patchVertex(uint32_t n, uint32_t i, uint32_t j) { return j * (n + 1) + i; }

// makeMixedPatch(n) with a third quad standing up from the interior edge between grid
// vertices (2, 2) and (3, 2): a fin, which is non-manifold and which partial
// re-smoothing refuses. The rest of the patch is ordinary.
inline Mesh makeFin(uint32_t n) {
    Mesh mesh = makeMixedPatch(n);
    const auto top = static_cast<uint32_t>(mesh.positions.size());
    const uint32_t a = patchVertex(n, 2, 2);
    const uint32_t b = patchVertex(n, 3, 2);
    mesh.positions.push_back(mesh.positions[a] + Vec3{0, 0, 0.5f});
    mesh.positions.push_back(mesh.positions[b] + Vec3{0, 0, 0.5f});
    mesh.addFace({a, b, top + 1, top});
    return mesh;
}

struct NamedMesh {
    std::string name;
    Mesh mesh;
};

// The manifold test meshes.
inline std::vector<NamedMesh> manifoldMeshes() {
    std::vector<NamedMesh> meshes;
    meshes.push_back({"quad sphere", makeQuadSphere(3)});
    meshes.push_back({"torus", makeTorus(8, 6, 1.0f, 0.35f)});
    meshes.push_back({"mixed patch", makeMixedPatch(6)});
    return meshes;
}

} // namespace cumadh::test
