#pragma once

// "Keep frozen region as a boundary" (PRD M5; ADR-014's freeze mask, ADR-024): the border
// between the frozen and the free part of the surface becomes an edge loop of the new mesh.
//
// The mask is per vertex, so the border between frozen and free faces is a staircase one
// source edge deep, which no quad mesh can follow at its own scale. So the border is taken
// as a smooth curve: the mask is smoothed (passes of averaging each vertex with the mean
// of its neighbours, reaching about a target quad's width) and the triangles are cut along
// the smoothed mask's 0.5 contour, so the curve is a chain of real edges. Those edges are
// QuadriFlow's feature edges; their vertices are held on the curve and the field follows
// it (quad_remesh.h FieldConstraints), its direction taken across half a quad of the curve.
// The cut moves nothing: its new vertices lie on the edges they split, and the mask itself
// (not the smoothed one) is interpolated there.

#include "core/mesh/mesh.h"
#include "remesh/quad_remesh.h"

#include <cstdint>

namespace cumadh::remesh {

struct FrozenBorder {
    Mesh mesh;                    // the triangles, cut along the border
    FieldConstraints constraints; // feature edges along the border, their ends held
};

// The border of `tri`'s freeze mask (see above), smoothed and with field directions at the
// scale of `targetFaces` quads over the whole surface. With no mask, or a mask that is all
// frozen or all free, `mesh` is `tri` and there are no constraints.
FrozenBorder frozenBorder(const Mesh& tri, uint32_t targetFaces);

} // namespace cumadh::remesh
