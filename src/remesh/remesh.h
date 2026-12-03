#pragma once

// A whole remesh (PRD M5 "QuadriFlow integration ... Project multires detail from old mesh
// onto new remeshed base"; ADR-024). Cumadh extension, PRD M5: Mudbox has no remesher.
//
//   1. The source: a copy of one level of the object's multires mesh (its final positions,
//      so visible sculpt layers are included at their opacity, and its freeze mask),
//      taken under the mesh lock by takeSource; everything after runs without the lock.
//   2. A source with fewer faces than the target is first smoothed by Catmull-Clark steps
//      until it has them (at most kMaxSmoothingSteps; not with preserve sharp edges): the
//      new quads then follow the smooth surface, not the level's flat polygons, and
//      reprojection samples the smoothed copy (fix request C-002).
//      Triangulated, and refused if it has no area (QuadriFlow cannot place quads on it);
//      with symmetry, cut at the mirror plane (symmetry_cut.h). Then split into its pieces
//      (mesh_pieces.h, ADR-024 amendment "Per piece"): steps 2-4 run per piece
//      (remesh_piece.h), each piece given its area's share of the target and at least
//      kMinimumPieceQuads; a piece QuadriFlow fails on (no faces, far fewer than asked, or,
//      with symmetry, its cut closed) is tried again up to twice, asked for more quads by its
//      shortfall and kept at no more than 1.25 times its share unless only a larger attempt
//      is usable (mesh_pieces.h retryTarget), and otherwise kept as its triangles. A piece denser than the
//      target needs is decimated to RemeshOptions::coarseTrianglesPerQuad triangles per target quad
//      (decimate.h, ADR-024 amendment "Pre-coarsening"); only steps 3 and 4 see the coarser surface,
//      reprojection samples the full source.
//   3. With "keep frozen region as a boundary", the triangles are cut along the frozen
//      region's smoothed border, whose edges become QuadriFlow's feature edges and field
//      constraints (frozen_border.h), so the new mesh has an edge loop along it.
//   4. QuadriFlow (quad_remesh.h), its output cleaned (mesh_cleanup.h) and any knot of
//      faces folded over each other, where the source does not fold as much, relaxed back
//      onto the surface; the base cage fitted so its limit surface lies on the piece's
//      surface (cage_fit.h, ADR-024 amendment "Cage fit"); the pieces joined; with
//      symmetry, mirrored and welded.
//   5. Reprojection (reproject.h): the new base with levels carrying the source's detail,
//      each new piece from its own source piece, each level vertex only near where its
//      parents found the source (ADR-024 amendment "Fold-safe reprojection").
//
// Progress: steps 2-4 take the first 60 %, reprojection the rest. Cancellation is checked
// between and inside the steps; a cancelled remesh returns no mesh and changes nothing.

#include "core/mesh/mesh.h"
#include "core/multires/multires_mesh.h"
#include "remesh/mesh_cleanup.h"
#include "remesh/quad_remesh.h"
#include "remesh/remesh_options.h"
#include "remesh/reproject.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace cumadh::remesh {

struct RemeshSource {
    Mesh surface;          // the level's faces and final positions, and its freeze mask (no UVs)
    std::size_t level = 0; // which level it was
};

// A copy of level `level` of `mesh` (kHighestLevel: the highest), which must be current
// (MultiresMesh::isCurrent): take it while holding the mesh lock.
RemeshSource takeSource(const MultiresMesh& mesh, std::size_t level);

struct RemeshReport {
    uint64_t sourceFaces = 0;
    uint32_t smoothingSteps = 0;     // Catmull-Clark steps a coarse level was smoothed by first
    uint64_t coarsenedTriangles = 0; // what QuadriFlow was given after pre-coarsening; 0: none
    double coarsenSeconds = 0.0;     // of quadSeconds
    double quadSeconds = 0.0;        // steps 2-4
    double reprojectSeconds = 0.0;   // step 5
    MeshStats base;                  // the new base mesh
    CleanupStats cleanup;
    uint64_t untangledVertices = 0; // moved to undo QuadriFlow's folds (remesh_piece.cpp untangleFolds)
    uint64_t untangleFoldsLeft = 0; // folded base edges the untangling could not open
    uint32_t seedRetries = 0;       // QuadriFlow runs again with another seed, as folds were left
    double densitySeconds = 0.0;    // of quadSeconds: adaptive density (remesh_density.h)
    uint64_t cageFitVertices = 0;   // base vertices the cage fit moved (cage_fit.h)
    uint64_t cageFitUndone = 0;     // of its moves, undone because they would have folded a face
    double cageFitSeconds = 0.0;    // of quadSeconds
    uint64_t unweldedSeam = 0;      // symmetry: border vertices too far from the plane to weld
    uint64_t frozenBorderEdges = 0; // feature edges from the frozen region's border
    uint32_t pieces = 0;            // separate pieces remeshed one by one (mesh_pieces.h)
    uint32_t keptPieces = 0; // of which kept as their triangles (too few, or QuadriFlow failed on them)
    uint32_t levels = 0;
    uint32_t wantedLevels = 0;
    bool limitedByMemory = false;
    uint64_t samples = 0;          // level vertices reprojected (reproject.h)
    uint64_t regionFallbacks = 0;  // of which found by the nearest point in their region
    uint64_t nearestFallbacks = 0; // of which by the whole surface's nearest point (last resort)
    uint64_t reprojectSpikes = 0;  // offsets the spike guard replaced
};

struct RemeshResult {
    bool ok = false;
    bool cancelled = false;
    std::string error; // English
    std::optional<MultiresMesh> mesh;
    RemeshReport report;
};

// The memory a remesh of `surface` with `options` is expected to take at its peak before
// reprojection (steps 2-4: the triangulated copy, pre-coarsening and QuadriFlow, whose split
// mesh, field hierarchy and flow graphs grow with the target), beyond the source itself. A
// conservative linear fit of cumadh_remesh_bench's measured peaks (TECHNICAL_DEBT.md TD-021).
uint64_t estimateRemeshBytes(const Mesh& surface, const RemeshOptions& options);
// The same for a surface of `triangles` triangles (remeshTriangleCount).
uint64_t estimateRemeshBytes(uint64_t triangles, const RemeshOptions& options);

// The triangles a remesh of `surface` works on (a quad counts two).
uint64_t remeshTriangleCount(const Mesh& surface);
// The memory of the copy of `surface` a remesh takes (takeSource), which the budget must hold
// beside the estimate.
uint64_t remeshSourceBytes(const Mesh& surface);

// The largest target (options.targetFaces, at most `ceiling`) whose estimate for a surface of
// `triangles` triangles fits in `availableBytes`; 0 when not even one quad fits. The Remesh
// dialog caps its target with it (TD-063); remeshSurface still refuses what does not fit.
uint32_t largestRemeshTarget(uint64_t triangles, uint64_t availableBytes, const RemeshOptions& options,
                             uint32_t ceiling);

// The fewest triangles (quads count two) a surface must have to be remeshed: fewer are
// refused up front, with an error saying so (a cube, 12, passes).
inline constexpr uint32_t kMinimumRemeshTriangles = 12;

// The fewest quads a piece of a model of several pieces is remeshed to (ADR-024 amendment
// "Per piece"): measured on the Skull starter's teeth, QuadriFlow gives a tooth no faces or a
// blob at 50 to 100 quads, and its shape within 0.6 % of the model's diagonal at 200.
inline constexpr uint32_t kMinimumPieceQuads = 200;

// The most Catmull-Clark steps a level coarser than the target is smoothed by before
// remeshing (fix request C-002): each has four times the faces, so 4 takes a 100-quad level
// to 25 600 quads.
inline constexpr uint32_t kMaxSmoothingSteps = 4;

// Remeshes `source` (see above). `levels` sets the reprojection's level count, memory budget
// and what else the budget must cover; options.levels, when not 0, overrides its count.
// With a CPU budget, a remesh whose estimate (estimateRemeshBytes), with the source and
// levels.heldElsewhere, exceeds it is refused before any work, saying how much it needs.
// Never throws: failures, out-of-memory included, come back in `error`.
RemeshResult remeshSurface(const RemeshSource& source, const RemeshOptions& options, ReprojectSettings levels,
                           const RemeshControl& control);

} // namespace cumadh::remesh
