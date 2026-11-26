#pragma once

// A mesh's display data on the GPU.
//
// Buffers, one per stream so each can be updated alone:
//   positions  Vec3 per vertex        (vertex buffer, binding 0)
//   normals    Vec3 per vertex        (vertex buffer, binding 1)
//   freeze     float per vertex       (vertex buffer, binding 2): the freeze mask for the
//                                      overlay (Mesh::freeze, 0 without one; ADR-014)
//   uvs        Vec2 per vertex        (binding 3, meshes with UVs only; lit shading)
//   tangents   4 x snorm16 per vertex (binding 4, likewise: xyz tangent, w handedness)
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
//
// A mesh with UVs is drawn with *display vertices* (render/display_vertices.h, ADR-018):
// the slots first, then the extra vertices its UV seams need, sorted by the slot they
// copy. The surface's triangles index display vertices, the wireframe's edges slots. A
// patch of slots also writes the extras of those slots, so every display vertex keeps
// the bits a full upload gives it.

#include "core/math/bounds.h"
#include "gpu/device.h"
#include "gpu/resources.h"
#include "render/display_vertices.h"

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace cumadh {
struct Mesh;
class LevelBvh;
struct VertexPatch;
} // namespace cumadh

namespace cumadh::gpu {
class Device;
}

namespace cumadh::render {

struct GpuMesh {
    gpu::Buffer positions;
    gpu::Buffer normals;
    gpu::Buffer freeze;
    gpu::Buffer uvs;      // empty without UVs
    gpu::Buffer tangents; // empty without UVs
    gpu::Buffer triangles;
    gpu::Buffer edges;
    uint32_t vertexCount = 0;          // slots
    std::vector<uint32_t> extraSource; // the slot each extra display vertex copies (ascending)
    uint32_t triangleIndexCount = 0;   // 3 per triangle
    uint32_t edgeIndexCount = 0;       // 2 per edge
    uint64_t orderId = 0;              // LevelBvh::orderId() of the vertex order, 0 = the mesh's own
    Aabb bounds;

    bool hasUvs() const { return static_cast<bool>(uvs); }

    // Computes normals, triangles and edges (and, with UVs, the display vertices with
    // their tangents, core/mesh/tangents.h) from `mesh` and uploads them, in `order`'s
    // slot order if given (it must be the BVH of `mesh`). Returns false with `error` set
    // if the mesh is too large or GPU memory runs out.
    bool upload(gpu::Device& device, const Mesh& mesh, const LevelBvh* order, std::string& error);

    // Appends the buffer writes that copy `patch` into the vertex buffers (positions,
    // then normals, then the freeze mask; each with the extras of the patched slots, whose
    // data goes into a new entry of `extras`, which must outlive the writes). False
    // (nothing appended) if it is in another order than the buffers or does not fit them.
    bool patchWrites(const VertexPatch& patch, std::vector<gpu::BufferWrite>& writes,
                     std::deque<ExtraPatch>& extras) const;
};

} // namespace cumadh::render
