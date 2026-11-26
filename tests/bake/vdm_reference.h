#pragma once

// A reference applier for absolute tangent vector displacement maps that follows
// Blender Cycles' documented code path (src/bake/vector_displacement.h), for the tests
// and for tools/vdm_validate.py's in-house check (PRD M4 "reproduces the high-res
// surface within 0.5 % of bounding-box diagonal").
//
// Cycles displaces a non-adaptive mesh at its vertices (intern/cycles/scene/
// mesh_displace.cpp): each vertex once, evaluated at a corner of the first triangle that
// uses it, so with that corner's UV and tangent attribute, and the vertex's own normal.
// The image texture is read with linear interpolation. The Vector Displacement node then
// adds tangent * x + normal * y + bitangent * z (decodeCyclesTangent).

#include "bake/baked_tile.h"
#include "bake/target_surface.h"
#include "core/math/vec.h"

#include <span>
#include <vector>

namespace cumadh::bake::testing {

struct VdmError {
    double maxDistance = 0.0; // largest distance of a displaced vertex from its reference
    double rmsDistance = 0.0;
    double diagonal = 0.0; // the reference's bounding-box diagonal

    double maxPercent() const { return 100.0 * maxDistance / diagonal; }
    double rmsPercent() const { return 100.0 * rmsDistance / diagonal; }
};

// The target surface's vertices displaced by `vdm` (tile 1001, absolute tangent) as
// Cycles displaces them; `scale` multiplies the map (0 gives the undisplaced surface).
std::vector<Vec3> displaceLikeCycles(const TargetSurface& surface, const BakedTile& vdm, float scale = 1.0f);

// Distances between `displaced` and `reference`, vertex by vertex.
VdmError compareVertices(std::span<const Vec3> displaced, std::span<const Vec3> reference);

} // namespace cumadh::bake::testing
