#pragma once

// Symmetric remeshing (PRD M5 "symmetry"; ADR-024, the plane as ADR-012's World or Local
// mirror): the source is cut at the mirror plane, the half on the plane's positive side is
// remeshed with its cut as a border QuadriFlow keeps, and the result is mirrored and the two
// halves welded on the plane. The topology is then mirrored exactly; the positions too
// (bit for bit about a plane through the origin, within a rounding about another), as
// QuadriFlow alone, solving the whole surface, would not give.

#include "core/mesh/mesh.h"
#include "remesh/remesh_options.h"

#include <cstdint>

namespace cumadh::remesh {

// The part of triangle mesh `tri` on the positive side of `plane` (distance >= 0), with
// every triangle the plane crosses clipped at it. Vertices within `snap` of the plane are
// moved onto it first, so near-plane vertices give no slivers; the cut's new vertices lie
// exactly on the plane, shared by the triangles on both sides of the edge they split. The
// freeze mask, if any, is carried (linearly along a cut edge). Empty if nothing is on the
// positive side.
Mesh cutAtPlane(const Mesh& tri, const MirrorPlane& plane, float snap);

// `half` (remeshed from a cutAtPlane result) mirrored and welded into one mesh: vertices
// within `snap` of the plane on an open border are moved onto it and shared by both halves;
// the mirror copy's faces are reversed so both halves face outwards. Returns the number of
// border vertices that were too far from the plane to weld (0 when the seam closed).
uint64_t mirrorAndWeld(Mesh& half, const MirrorPlane& plane, float snap);

// Whether `mesh` has a vertex on an open border (an edge one face uses) within `snap` of
// `plane`: a piece the plane cut has, and must keep, such a seam to be welded.
bool hasSeam(const Mesh& mesh, const MirrorPlane& plane, float snap);

} // namespace cumadh::remesh
