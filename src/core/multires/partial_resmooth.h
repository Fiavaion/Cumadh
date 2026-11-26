#pragma once

// Re-smoothing only the part of a subdivision level that an edit below it can reach
// (ARCHITECTURE §2.2 rebuild rule; ADR-008; ADR-009).
//
// Regions are sets of base faces (a flag per base face). An edit of level e is recorded
// as the base faces owning the moved vertices (level_bvh.h), whose closure contains
// them. What it can change at level k > e:
//   - Catmull-Clark support: a child vertex of level j depends on the level-(j-1)
//     faces around its parent (face, edge or vertex), i.e. one ring of level-(j-1)
//     faces around what changed there;
//   - frames: a level-j frame depends on the smoothed positions of the level-j faces
//     around its vertex, one more ring of level-j faces (and the final position
//     smoothed + frame * detail moves with it).
// A level-(j-1) face ring is two level-j face rings (a coarse face is two fine faces
// across), so with t_e = 0 the reach in level-j face rings is t_j = 2 (t_(j-1) + 1) + 1.
// Crossing a base face takes 2^k level-k face rings, so the change at level k stays
// within ceil(t_k / 2^k) rings of base faces around the edited ones (resmoothReach):
// 2 rings from an edit of level 0 to level 1, at most 3 from level 0 to any level, at
// most 2 from level 1 and above.
//
// resmoothRegion() recomputes, for every vertex of level k in the closure of the region
// (the children of the region's level-(k-1) faces, their edges and their vertices), its
// smoothed position, frame and final position. The stencils replicate OpenSubdiv's
// PrimvarRefiner with the rules subdivision.h uses, weight for weight and in the same
// order (face weights, then edge weights, then the vertex weight; edge faces in face
// order; vertex faces and edges counter-clockwise from the lowest face, or from the
// face after the boundary), so the result equals a full re-smoothing bit for bit. That
// holds for manifold topology; a region with a non-manifold edge or vertex, or a face
// that repeats a vertex, is refused (false) and the level is re-smoothed in full.

#include "core/math/vec.h"
#include "core/mesh/adjacency.h"
#include "core/multires/sculpt_layers.h"
#include "core/multires/tangent_frame.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cumadh {

struct Mesh;

// The faces around each vertex of the base mesh, for growing regions.
CompressedRows baseVertexFaces(const Mesh& base);

// How many rings of base faces around the edited ones an edit of level `edited` can
// change at level `level` (> edited), frames included.
uint32_t resmoothReach(std::size_t edited, std::size_t level);

// Adds to `region` (a flag per base face) every face sharing a vertex with it, `rings`
// times.
void growRegion(const Mesh& base, const CompressedRows& vertexFaces, std::vector<uint8_t>& region,
                uint32_t rings);

// A level's arrays, all one per vertex of `topology` (the level mesh, whose faces are
// read; its positions are written through `positions`).
struct LevelArrays {
    const Mesh& topology;
    std::span<Vec3> smoothed;
    std::span<TangentFrame> frames;
    std::span<const Vec3> detail;
    std::span<Vec3> positions;
    const LayerStack& layers; // final = smoothed + frame * layeredOffset(detail, layers)
};

// Re-smooths level `index` (>= 1) inside `region` from the final positions of
// `coarse`, level index - 1 (see above). False, with part of the region possibly
// written, if the region is not manifold: the caller then re-smooths the whole level.
// `recomputed`, if given, receives the number of level vertices recomputed.
bool resmoothRegion(const Mesh& base, const CompressedRows& vertexFaces, std::size_t index,
                    const Mesh& coarse, std::span<const uint8_t> region, const LevelArrays& level,
                    uint64_t* recomputed = nullptr);

} // namespace cumadh
