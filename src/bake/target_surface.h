#pragma once

// The target surface of a map extraction: the surface the map will be applied to, whose
// UV layout the texels cover and whose tangent frames the tangent-space maps are written
// in (MUDBOX_PARITY §6 "Target: same mesh at lower level or a different object (target
// mesh with UVs)", "smooth target UVs (yes/no)"; ADR-016).
//
// "Smooth Target Model" (Mudbox's default, on): the target is not baked as its flat
// polygons but as its Catmull-Clark subdivision, `smoothSteps` uniform steps of the same
// subdivision Cumadh's levels use (core/multires/subdivision.h: OpenSubdiv, boundary edges
// and corners kept, no creases). That is the surface a renderer displaces when the low
// mesh is subdivided at render time (Blender's Subdivision Surface modifier with
// "Keep Corners" UVs and the limit surface off, Arnold's catclark subdivision), so
// what a displacement map adds lands where the high mesh was. With the Subdivision
// method (correspondence.h) the steps are exactly the levels between target and
// source, so the subdivided target has the source level's topology vertex for vertex.
//
// "Smooth Target UVs": on, UVs are refined with the positions (OpenSubdiv face-varying,
// island corners pinned: what Blender's "Keep Corners" and Arnold's "pin_corners" do);
// off, they are interpolated linearly inside each original face, so the UV layout the
// user made stays exactly as drawn (Mudbox: only meaningful with Smooth Target Model on).
//
// Smooth Target Model off: the target is baked as its own polygons (smoothSteps = 0),
// shaded smooth (interpolated vertex normals), as Blender, xNormal and Mudbox ray cast.

#include "bake/tangent_space.h"
#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cumadh::bake {

struct TargetSurface {
    Mesh mesh;                 // positions, faces, corners and per-corner UVs
    std::vector<Vec3> normals; // per vertex, angle weighted (tangent_space.h)
    FanTriangles triangles;    // what texels are rasterised over
    CornerTangents tangents;   // MikkTSpace, 3 per triangle
};

// Builds the target surface from `target` (positions as given; it must have one UV per
// corner), subdivided `smoothSteps` times. False with `error` set if it has no UVs or
// cannot be subdivided.
bool buildTargetSurface(const Mesh& target, uint32_t smoothSteps, bool smoothUVs, TargetSurface& out,
                        std::string& error);

// One step of linear UV refinement: given `coarse` with its per-corner `coarseUVs` and
// `fine`, the Catmull-Clark child of `coarse` (subdivide()'s output topology), the
// per-corner UVs of `fine` interpolated linearly inside each coarse face: a vertex child
// keeps its corner's UV, an edge child gets the edge's midpoint, a face child the
// corners' mean. False if `fine` is not `coarse`'s child.
bool refineUVsLinearly(const Mesh& coarse, const std::vector<Vec2>& coarseUVs, const Mesh& fine,
                       std::vector<Vec2>& fineUVs);

// A point of the target surface: triangle `triangle` at barycentric weights `bary` for
// its three corners (sum 1).
struct TargetSample {
    uint32_t triangle = 0;
    Vec3 bary;
    Vec3 position;
    InterpolatedFrame frame; // unnormalised vN, vT and the sign (tangent_space.h)
    Vec3 dPdu;               // the triangle's derivatives along u and v (world per UV unit)
    Vec3 dPdv;
};
TargetSample sampleTarget(const TargetSurface& surface, uint32_t triangle, Vec3 bary);

} // namespace cumadh::bake
