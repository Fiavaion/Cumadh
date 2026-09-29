#include "core/multires/memory_estimate.h"

#include "core/math/vec.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"
#include "core/multires/tangent_frame.h"

#include <algorithm>

namespace cre {
namespace {

// Sizes of what a level stores (see MultiresLevel and Mesh).
constexpr uint64_t kPosition = sizeof(Vec3);
constexpr uint64_t kFrame = sizeof(TangentFrame);
constexpr uint64_t kFace = sizeof(Face);
constexpr uint64_t kIndex = sizeof(uint32_t);
constexpr uint64_t kUv = sizeof(Vec2);
constexpr uint64_t kEdge = sizeof(Edge);

// The OpenSubdiv refiner that builds a level holds the full topology of the level
// below (face, edge and vertex relations with their local indices and tags) and only
// the face-vertex lists of the new level (fullTopologyInLastLevel off). These
// per-element costs were measured with cre_multires_bench on Windows x64 (the peak
// private bytes during a build minus what stays afterwards, docs/STATUS.md M2) and
// rounded up; the refiner's own layout is OpenSubdiv's (Vtr::internal::Level).
constexpr uint64_t kRefinerPerParentVertex = 64;
constexpr uint64_t kRefinerPerParentEdge = 40;
constexpr uint64_t kRefinerPerParentFace = 40;
constexpr uint64_t kRefinerPerChildFace = 24;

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
    return counts.vertices * 2 * kPosition + triangles * 3 * kIndex + counts.edges * kEdge;
}

uint64_t buildTransientBytes(const LevelCounts& parent) {
    const LevelCounts child = refinedCounts(parent);
    // The refiner, and the face sizes it is described with.
    uint64_t build = parent.vertices * kRefinerPerParentVertex + parent.edges * kRefinerPerParentEdge +
                     parent.faces * (kRefinerPerParentFace + kIndex) + child.faces * kRefinerPerChildFace;
    if (parent.uvs) {
        // Welding the parent's per-corner UVs into face-varying values (a vertex ->
        // corners table, a value per corner at most, an index per corner), then the
        // child's values before they are expanded to its corners.
        build +=
            (parent.vertices + 1) * kIndex + parent.corners * (kIndex + kIndex + kUv) + child.corners * kUv;
    }
    // Preparing the upload: normals, triangle indices and edges are made one at a
    // time, and uniqueEdges needs one index per corner of scratch next to its result.
    const uint64_t normals = child.vertices * kPosition;
    const uint64_t triangles = (child.corners - 2 * child.faces) * 3 * kIndex;
    const uint64_t edges = child.edges * kEdge + child.corners * kIndex;
    return std::max(build, std::max({normals, triangles, edges}));
}

MemoryEstimate estimateNextLevel(const LevelCounts& top) {
    const LevelCounts next = refinedCounts(top);
    return MemoryEstimate{levelCpuBytes(next, false), levelGpuBytes(next), buildTransientBytes(top)};
}

} // namespace cre
