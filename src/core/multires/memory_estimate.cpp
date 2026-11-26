#include "core/multires/memory_estimate.h"

#include "core/math/vec.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"
#include "core/multires/tangent_frame.h"

#include <algorithm>

namespace cumadh {
namespace {

// Sizes of what a level stores (see MultiresLevel and Mesh).
constexpr uint64_t kPosition = sizeof(Vec3);
constexpr uint64_t kFrame = sizeof(TangentFrame);
constexpr uint64_t kFace = sizeof(Face);
constexpr uint64_t kIndex = sizeof(uint32_t);
constexpr uint64_t kUv = sizeof(Vec2);
constexpr uint64_t kEdge = sizeof(Edge);
constexpr uint64_t kFreeze = sizeof(float);

// The OpenSubdiv refiner that builds a level holds the full topology of the level
// below (face, edge and vertex relations with their local indices, tags and the maps
// to their children) and only the face lists of the new one (fullTopologyInLastLevel
// off). Per-element costs fitted to the peak memory of cumadh_multires_bench in a release
// build on Windows x64 (docs/STATUS.md M2): a 1 M-quad base needed 506 bytes per base
// vertex, a 2 M-triangle base on the same 1 M vertices 730, and every quad level above
// a 10 k-quad torus 507. Two bases fix two combinations, so the split below follows
// OpenSubdiv's layout (Vtr::internal::Level and Refinement) and reproduces both totals.
constexpr uint64_t kRefinerPerParentVertex = 138;
constexpr uint64_t kRefinerPerParentEdge = 80;
constexpr uint64_t kRefinerPerParentFace = 76; // plus the face size it is described with
constexpr uint64_t kRefinerPerChildFace = 32;

} // namespace

LevelCounts refinedCounts(const LevelCounts& level) {
    LevelCounts next;
    next.vertices = level.vertices + level.edges + level.faces;
    next.edges = 2 * level.edges + level.corners;
    next.faces = level.corners;
    next.corners = 4 * level.corners;
    next.uvs = level.uvs;
    return next;
}

uint64_t levelCpuBytes(const LevelCounts& counts, bool base) {
    uint64_t bytes = counts.vertices * kPosition + counts.faces * kFace + counts.corners * kIndex;
    if (counts.uvs) {
        bytes += counts.corners * kUv;
    }
    if (!base) {
        bytes += counts.vertices * (kPosition /* smoothed */ + kFrame + kPosition /* detail */);
    }
    return bytes;
}

uint64_t levelGpuBytes(const LevelCounts& counts) {
    // Fan triangulation: an n-gon gives n - 2 triangles, so C - 2F in all.
    const uint64_t triangles = counts.corners - 2 * counts.faces;
    // Per vertex: position, normal and the freeze overlay's value (render::GpuMesh).
    return counts.vertices * (2 * kPosition + kFreeze) + triangles * 3 * kIndex + counts.edges * kEdge;
}

uint64_t levelBvhBytes(const LevelCounts& counts) {
    // Per vertex: its owner cell, its slot and the slot's vertex. Per leaf (at most
    // about two per LevelBvh::kDefaultLeafFaces faces): two nodes, the leaf, its
    // neighbour list and flag, a few hundred bytes, folded into half a byte per face.
    // The per-cell arrays (level_bvh.h) are added by MultiresMesh::estimateNextLevel,
    // which knows the base; multires_mesh_test.cpp checks the sum against the real BVH.
    return counts.vertices * 3 * kIndex + counts.faces / 2;
}

uint64_t buildTransientBytes(const LevelCounts& parent) {
    const LevelCounts child = refinedCounts(parent);
    // The refiner, and the face sizes it is described with.
    uint64_t build = parent.vertices * kRefinerPerParentVertex + parent.edges * kRefinerPerParentEdge +
                     parent.faces * (kRefinerPerParentFace + kIndex) + child.faces * kRefinerPerChildFace;
    if (parent.uvs) {
        // Welding the parent's per-corner UVs into face-varying values (a vertex ->
        // corners table, a value per corner at most, an index per corner and the
        // refiner's own copy of those indices), then the child's values before they are
        // expanded to its corners.
        build += (parent.vertices + 1) * kIndex + parent.corners * (3 * kIndex + kUv) + child.corners * kUv;
    }
    // Preparing the upload: normals, triangle indices and edges are made one at a
    // time, and uniqueEdges needs one index per corner of scratch next to its result.
    // Normals are computed per vertex, then copied into slot order (level_bvh.h).
    const uint64_t normals = child.vertices * kPosition * 2;
    const uint64_t triangles = (child.corners - 2 * child.faces) * 3 * kIndex;
    const uint64_t edges = child.edges * kEdge + child.corners * kIndex;
    return std::max(build, std::max({normals, triangles, edges}));
}

MemoryEstimate estimateNextLevel(const LevelCounts& top) {
    const LevelCounts next = refinedCounts(top);
    return MemoryEstimate{levelCpuBytes(next, false), levelBvhBytes(next), levelGpuBytes(next),
                          buildTransientBytes(top)};
}

} // namespace cumadh
