#pragma once

// Helpers for the Auto UV tests (src/uv, PRD M5, ADR-025): the test head, a mesh with new
// UVs, stock xatlas with its default options for comparison, and seam lengths in a region.
//
// The test head is the procedural head proxy of the topological symmetry tests
// (tests/core/mesh/mirror_test_meshes.h: a quad sphere stretched into a head with a nose
// and jaw, the face and crown poked into triangle fans, numbering shuffled, mirrored in X
// only). It is generated, not committed, so it has no licence beyond Cumadh's own.

#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"
#include "core/mesh/mirror_test_meshes.h"
#include "uv/uv_metrics.h"

#include <xatlas.h>

#include <functional>
#include <vector>

namespace cumadh::uv_test {

// The acceptance head: a 16 x 16 quad sphere's 1 536 quads, the face and crown poked into
// fans: 2 610 faces, 1 896 vertices.
inline constexpr uint32_t kHeadResolution = 16;

inline Mesh testHead(bool posed = false) { return test::makeHeadProxy(kHeadResolution, posed).mesh; }

inline Mesh withUvs(Mesh mesh, std::vector<Vec2> uvs) {
    mesh.uvs = std::move(uvs);
    return mesh;
}

// Stock xatlas, default ChartOptions and PackOptions, on the same fan triangles: the
// reference for "stretch metric within xatlas defaults". Returns its stretch.
inline uv::Stretch stockXatlasStretch(const Mesh& mesh) {
    std::vector<uint32_t> indices;
    for (const Face& face : mesh.faces) {
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            indices.push_back(mesh.corners[face.firstCorner]);
            indices.push_back(mesh.corners[face.firstCorner + i]);
            indices.push_back(mesh.corners[face.firstCorner + i + 1]);
        }
    }
    xatlas::Atlas* atlas = xatlas::Create();
    xatlas::MeshDecl decl;
    decl.vertexPositionData = mesh.positions.data();
    decl.vertexPositionStride = sizeof(Vec3);
    decl.vertexCount = mesh.vertexCount();
    decl.indexData = indices.data();
    decl.indexCount = static_cast<uint32_t>(indices.size());
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    uv::Stretch stretch;
    if (xatlas::AddMesh(atlas, decl) == xatlas::AddMeshError::Success) {
        xatlas::Generate(atlas);
        const xatlas::Mesh& out = atlas->meshes[0];
        std::vector<Vec3> positions;
        std::vector<Vec2> uvs;
        for (uint32_t i = 0; i < out.indexCount; ++i) {
            const xatlas::Vertex& v = out.vertexArray[out.indexArray[i]];
            positions.push_back(mesh.positions[v.xref]);
            uvs.push_back(Vec2{v.uv[0], v.uv[1]});
        }
        stretch = uv::measureStretch(positions, uvs);
    }
    xatlas::Destroy(atlas);
    return stretch;
}

// The 3D length of the layout's seams with both ends where `inside` holds.
inline double seamLengthWhere(const Mesh& mesh, const std::function<bool(Vec3)>& inside) {
    const Adjacency adjacency = buildAdjacency(mesh);
    double total = 0.0;
    for (const Edge& edge : uv::uvSeamEdges(mesh, adjacency)) {
        const Vec3 a = mesh.positions[edge.v0];
        const Vec3 b = mesh.positions[edge.v1];
        if (inside(a) && inside(b)) {
            total += length(b - a);
        }
    }
    return total;
}

// A mask over the vertices: 1 where `inside` holds.
inline std::vector<float> maskWhere(const Mesh& mesh, const std::function<bool(Vec3)>& inside) {
    std::vector<float> mask(mesh.vertexCount(), 0.0f);
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        mask[v] = inside(mesh.positions[v]) ? 1.0f : 0.0f;
    }
    return mask;
}

} // namespace cumadh::uv_test
