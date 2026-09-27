#pragma once

// A mesh's display data on the GPU.
//
// Buffers, one per stream so each can be updated alone:
//   positions  Vec3 per vertex        (vertex buffer, binding 0)
//   normals    Vec3 per vertex        (vertex buffer, binding 1)
//   triangles  3 x uint32 per triangle (index buffer for the surface)
//   edges      2 x uint32 per edge     (index buffer for the wireframe overlay)
// Indices are 32-bit, so a mesh can have up to 4 G vertices; 20 M polygons need
// about 1 GB of GPU memory in total. The vertex buffers are TRANSFER_DST, so a later
// milestone can re-upload just the vertex ranges a brush changed (gpu::Device::uploadBuffer
// takes an offset) without rebuilding anything.

#include "core/math/bounds.h"
#include "gpu/resources.h"

#include <cstdint>
#include <string>

namespace cre {
struct Mesh;
}

namespace cre::gpu {
class Device;
}

namespace cre::render {

struct GpuMesh {
    gpu::Buffer positions;
    gpu::Buffer normals;
    gpu::Buffer triangles;
    gpu::Buffer edges;
    uint32_t vertexCount = 0;
    uint32_t triangleIndexCount = 0; // 3 per triangle
    uint32_t edgeIndexCount = 0;     // 2 per edge
    Aabb bounds;

    // Computes normals, triangles and edges from `mesh` and uploads them. Returns false
    // with `error` set if the mesh is too large or GPU memory runs out.
    bool upload(gpu::Device& device, const Mesh& mesh, std::string& error);
};

} // namespace cre::render
