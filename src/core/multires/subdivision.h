#pragma once

// One Catmull-Clark subdivision step, by Pixar's OpenSubdiv (PRD D6, ADR-008). This
// file is the only one that includes OpenSubdiv; the rest of Cumadh sees plain meshes.
//
// Rules chosen (OpenSubdiv's Sdc::Options):
// - Scheme: Catmull-Clark. Triangles and n-gons become n quads, so every level above
//   the base is all quads.
// - Vertex boundaries: VTX_BOUNDARY_EDGE_AND_CORNER. Open borders stay smooth curves
//   that keep their end points, and corner vertices (one face) stay where they are: a
//   plane keeps its corners, as Maya's smooth mesh does by default.
// - UV (face-varying) boundaries: FVAR_LINEAR_CORNERS_ONLY. UVs are smoothed like
//   positions inside UV islands and along their borders, but the corners of the
//   islands are pinned, so islands do not shrink away from their corners (the
//   "keep corners" choice of Blender and most renderers).
// - Creases: none yet (edge and vertex sharpness are zero).
// Child numbering is OpenSubdiv's default: the first vertices of the new level are the
// children of the old level's vertices, in the same order; the children of old face f
// are consecutive faces. Both stay the same when a level is re-smoothed, which is what
// lets stored offsets be applied again (MultiresMesh).
//
// Memory: the refiner holds the full topology of the coarse level and only the face
// lists of the new one (fullTopologyInLastLevel off), and is freed before returning.

#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cumadh {

struct SubdivisionResult {
    // The new level: topology, smoothed positions, UVs if the input had them, and its
    // freeze mask carried up linearly if the input had one (ADR-014).
    Mesh mesh;
    uint64_t coarseEdges = 0; // the unique edges of the input, as OpenSubdiv counted them
    std::string error;        // empty on success

    bool ok() const { return error.empty(); }
};

// The level one step above `coarse`, whose vertices are placed at `positions` (one per
// vertex of `coarse`; coarse.positions is not read). Fails with an error, not an
// exception, on topology OpenSubdiv refuses, faces with fewer than three corners, or a
// result too large for 32-bit indices. Running out of memory throws std::bad_alloc.
SubdivisionResult subdivide(const Mesh& coarse, std::span<const Vec3> positions);

// Re-smooths the level above `coarse` after `positions` changed: writes into `fine`
// exactly what subdivide(coarse, positions).mesh.positions would hold, without
// building its faces or UVs. `fine` must have that level's vertex count.
bool smoothInto(const Mesh& coarse, std::span<const Vec3> positions, std::span<Vec3> fine,
                std::string& error);

// The UVs of the level above `coarse` for `coarseUvs` (one per corner of `coarse`; its own
// uvs are not read): one per corner of that level, in its corner order, exactly what
// subdivide() would give a mesh with those UVs, without building positions. Empty when
// `coarseUvs` is. What replacing a base's UVs (Auto UV, ADR-025) runs level by level.
// False, with `error`, on a size mismatch or topology OpenSubdiv refuses.
bool subdivideUvs(const Mesh& coarse, std::span<const Vec2> coarseUvs, std::vector<Vec2>& fineUvs,
                  std::string& error);

// Whether every face's corners lie inside mesh.corners and every corner names a vertex
// of mesh.positions (what readers guarantee, and what OpenSubdiv needs to be safe).
bool cornersInRange(const Mesh& mesh);

} // namespace cumadh
