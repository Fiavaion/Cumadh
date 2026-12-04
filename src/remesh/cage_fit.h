#pragma once

// The cage fit (docs/design/remesh-rework.md R3, F3; ADR-024 amendment "Cage fit"): QuadriFlow
// puts the new base's vertices on the old surface, so its faces are chords, and the base's
// Catmull-Clark limit surface lies inside its cage: on rounded shapes the base level loses
// volume and every level above must carry the difference as offsets (larger offsets, likelier
// spikes). The fit moves the base's vertices so that its limit surface lies on the old one.
//
// A few damped rounds, each: the base's limit positions (one Catmull-Clark step, ADR-008's
// rules, then the limit stencil of the quads around each vertex: (n^2 v + 4 sum e + sum d) /
// (n (n + 5)) for an interior vertex of valence n, its edge neighbours e and the opposite
// corners d of its quads; (a + 4 v + b) / 6 along an open border; a corner, one face, stays);
// each limit position's nearest point of the old surface on a triangle facing the limit
// normal's way (so a vertex on a thin wall does not take the far side); each vertex moved
// by kCageFitDamping times the difference, at most half its mean edge length. A move that
// would turn a base face over (its normal against its normal before the round), give a face a
// reflex corner it did not have (Catmull-Clark folds such a quad, as on the Bear starter),
// or fold an edge that was not folded (its faces' normals more than 90 degrees apart), is
// undone for the faces' vertices. Held: vertices of `held` (the frozen region's border loop) and of open
// borders, and with preserve sharp edges those of the base's sharp edges (the limit surface
// rounds them, so fitting it would pull the kept edges and corners off the source); with a
// mirror plane, an open-border vertex on the plane (the symmetry cut) is put on it and moves
// along it only, so the halves still weld, and the limit positions are those of the half
// welded to its mirror image, so the cut is fitted as the interior it becomes once welded
// (fitting it as an open border left a groove along the plane); a cut face is also undone if
// it would fold against its mirror image.

#include "bake/correspondence.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"
#include "remesh/remesh_options.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace cumadh::remesh {

inline constexpr uint32_t kCageFitRounds = 4;
inline constexpr float kCageFitDamping = 0.8f;

struct CageFitOptions {
    std::optional<MirrorPlane> seam; // the symmetry cut's plane, if any
    float seamSnap = 0.0f;           // an open-border vertex this near the plane is on the cut
    std::vector<uint8_t> held;       // per base vertex, not moved; empty: none
    float sharpDegrees = 0.0f;       // > 0: vertices of edges whose faces turn more are held
    // The vertices themselves are fitted, not their limit positions: for a base that gets no
    // levels (RemeshOptions::levels 0), shown as its polygons, whose vertices belong on the
    // old surface (QuadriFlow's are on the coarsened copy it solved on, or moved off it by
    // the untangling). Same rounds, facing search, reach and fold guards.
    bool polygonal = false;
};

struct CageFit {
    uint32_t moved = 0;        // vertices moved, counted once each
    uint32_t undone = 0;       // moves undone because they would have folded a face
    double distanceBefore = 0; // the largest limit position's distance from the surface, before
    double distanceAfter = 0;  // ... and after (before the last round's moves)
};

// The limit positions of `mesh`'s vertices at `positions` (see above). Empty when OpenSubdiv
// refuses the topology.
std::vector<Vec3> limitPositions(const Mesh& mesh, std::span<const Vec3> positions);

// The fit's undo (see above): every face of `mesh` (`adjacency` its own) that its moves from
// `before` turn over, give a reflex corner it did not have, or fold against a neighbour it
// was not folded against has its vertices put back at `before`, until no face is so.
// Returns the vertex moves undone.
// With `seam`, a face with an edge on the cut (both ends flagged in `onSeam`) that would fold
// against its mirror image is undone too.
uint32_t undoFolds(Mesh& mesh, const Adjacency& adjacency, std::span<const Vec3> before,
                   const std::optional<MirrorPlane>& seam = std::nullopt,
                   std::span<const uint8_t> onSeam = {});

// Fits `base` to `surface` (see above).
CageFit fitCage(Mesh& base, const Mesh& surface, const CageFitOptions& options);
// The same against a surface whose BVH is built (bake::buildSourceSurface with its BVH), so
// several attempts at a piece (remesh_piece.cpp, the seed retries) build it once.
CageFit fitCage(Mesh& base, const bake::SourceSurface& surface, const CageFitOptions& options);

} // namespace cumadh::remesh
