#pragma once

// A mesh's display data on the GPU.
//
// Buffers, one per stream so each can be updated alone:
//   positions  Vec3 per vertex        (vertex buffer, binding 0)
//   normals    Vec3 per vertex        (vertex buffer, binding 1)
//   freeze     float per vertex       (vertex buffer, binding 2): the freeze mask for the
//                                      overlay (Mesh::freeze, 0 without one; ADR-014)
//   triangles  3 x uint32 per triangle (index buffer for the surface)
//   edges      2 x uint32 per edge     (index buffer for the wireframe overlay)
// Indices are 32-bit, so a mesh can have up to 4 G vertices; 20 M polygons need
// about 1 GB of GPU memory in total.
//
// Vertex order (ADR-009): given the level's BVH, vertices are stored in its slot order
// (core/bvh/level_bvh.h) and the index buffers refer to slots, so each BVH leaf's
// vertices are one contiguous range of both vertex buffers and a sculpted leaf is
// updated with one copy region per buffer (Renderer::vertexPatchWrites). `orderId`
// records the order; patches in another order are refused. Without a BVH the mesh's own
// vertex order is used (orderId 0) and no patch applies.

#include "core/math/bounds.h"
#include "gpu/device.h"
#include "gpu/resources.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cre {
struct Mesh;
class LevelBvh;
struct VertexPatch;
} // namespace cre

namespace cre::gpu {
class Device;
}

namespace cre::render {

struct GpuMesh {
    gpu::Buffer positions;
    gpu::Buffer normals;
    gpu::Buffer freeze;
    gpu::Buffer triangles;
    gpu::Buffer edges;
    uint32_t vertexCount = 0;
    uint32_t triangleIndexCount = 0; // 3 per triangle
    uint32_t edgeIndexCount = 0;     // 2 per edge
    uint64_t orderId = 0;            // LevelBvh::orderId() of the vertex order, 0 = the mesh's own
    Aabb bounds;

    // Computes normals, triangles and edges from `mesh` and uploads them, in `order`'s
    // slot order if given (it must be the BVH of `mesh`). Returns false with `error` set
    // if the mesh is too large or GPU memory runs out.
    bool upload(gpu::Device& device, const Mesh& mesh, const LevelBvh* order, std::string& error);

    // Appends the buffer writes that copy `patch` into the vertex buffers (positions,
    // then normals, then the freeze mask). False (nothing appended) if it is in another order than the
    // buffers or does not fit them.
    bool patchWrites(const VertexPatch& patch, std::vector<gpu::BufferWrite>& writes) const;
};

} // namespace cre::render
