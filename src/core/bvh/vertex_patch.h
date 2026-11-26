#pragma once

// A partial update of a level's GPU vertex buffers: the positions, normals and freeze
// mask values (ADR-014) of the leaves whose vertices changed, in slot order (ARCHITECTURE §3 "GpuUploader",
// §6 "per-BVH-node vertex ranges"; level_bvh.h; ADR-009).
//
// Whoever owns the mesh after an edit builds a patch from it (the stroke worker after
// each batch; the UI thread after an undo or redo job has returned the mesh to it);
// the render thread only copies the patch into the buffers (render::Renderer::
// vertexPatchWrites, recorded into the next frame). The render thread therefore never
// reads a mesh that is being written (ADR-006).
//
// A moved vertex changes its own position and the normals of every vertex that shares
// a face with it. Those vertices are owned by the moved vertex's leaf or a neighbour
// (level_bvh.h), so a patch carries whole leaves: the ones that own moved vertices and
// their neighbours. Normals are recomputed exactly as computeVertexNormals computes
// them (the unit normals of the faces around the vertex weighted by the faces' angles
// there, summed in ascending face order, then normalised), so a patched buffer holds the same bits as a full
// upload. The faces needed for that are those of the neighbours' neighbours.

#include "core/math/vec.h"

#include <cstdint>
#include <span>
#include <vector>

namespace cumadh {

struct Mesh;
class LevelBvh;

struct VertexPatch {
    // A leaf's slots [firstSlot, firstSlot + count), whose data starts at `offset` in
    // positions and normals.
    struct Range {
        uint32_t leaf = 0;
        uint32_t firstSlot = 0;
        uint32_t count = 0;
        uint32_t offset = 0;
    };

    uint64_t orderId = 0;      // LevelBvh::orderId() of the numbering the slots are in
    std::vector<Range> ranges; // ascending leaf (and slot)
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<float> freeze; // Mesh::freeze (0 where the level has no mask), for the overlay

    bool empty() const { return ranges.empty(); }
};

// The patch after the vertices owned by `movedLeaves` changed in `level` (which `bvh`
// was built for, with its boxes refit): those leaves and their neighbours.
VertexPatch makeVertexPatch(const Mesh& level, const LevelBvh& bvh, std::span<const uint32_t> movedLeaves);

// One patch equivalent to applying `patches` in order (oldest first): every leaf any of
// them carries, with its data from the newest one that carries it. Patches in another
// order than the newest one's are skipped: their slots mean different vertices.
VertexPatch mergeVertexPatches(std::span<const VertexPatch* const> patches);

} // namespace cumadh
