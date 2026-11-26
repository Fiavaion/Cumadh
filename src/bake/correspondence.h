#pragma once

// Where a point of the target surface finds the source (high-resolution) surface
// (MUDBOX_PARITY §6 "Source: mesh + level (high)", "search distance (best guess +
// manual)"; Mudbox's "Method" and "Choose Samples" options; ADR-016).
//
// Two methods, as in Mudbox:
//
// Subdivision (Cumadh's default whenever it applies). The target, subdivided as many steps
// as the source level is above it (target_surface.h), has the source level's topology:
// the same faces, corners and vertex numbering (OpenSubdiv's child numbering,
// subdivision.h). So a point at barycentric weights w in fan triangle t of the
// subdivided target corresponds to the point at the same w in the same triangle of the
// source level, exactly: no search, no misses, no artefacts where surfaces fold or
// overlap. This is Mudbox's "Subdivision" method ("the corresponding point at a higher
// subdivision level on the same model"), and it is also how Mudbox requires a vector
// displacement source and target to relate ("the same model, or two models that share an
// identical topology"). It applies when the source mesh has exactly the subdivided
// target's faces and corners (a level of the same multires mesh, or a separate object
// with that topology); otherwise the bake falls back to ray casting and says so.
//
// Ray casting (any source mesh). From the target point p along its interpolated,
// normalised normal n, within the search distance d on both sides, on the source's BVH
// (core/bvh/level_bvh.h, both sides of every face count). Which hit, when the segment
// [p - d n, p + d n] crosses the source more than once (Mudbox "Choose Samples"):
//   Closest          the hit nearest p (ties: the outward one);
//   FurthestOutside  the hit nearest p + d n (cast from there towards -n), as a cage
//                    bake (Blender's "extrusion", xNormal's "front ray distance");
//   FurthestInside   the hit nearest p - d n (cast from there towards +n).
// A target point whose segment meets nothing is a miss (counted in the result; its maps
// get "no detail" there: zero displacement, the target's own normal).
//
// Either way the source point's normal is the source's interpolated, normalised vertex
// normal (angle weighted, tangent_space.h), its smooth shading normal, as Blender's and
// xNormal's bakers read high meshes.

#include "bake/target_surface.h"
#include "core/bvh/level_bvh.h"
#include "core/math/bounds.h"
#include "core/mesh/mesh.h"

#include <memory>
#include <string>
#include <vector>

namespace cumadh::bake {

enum class Method : uint8_t { Subdivision, RayCasting };
enum class SampleChoice : uint8_t { Closest, FurthestOutside, FurthestInside };

struct SourceSurface {
    const Mesh* mesh = nullptr;
    std::vector<Vec3> normals;     // per vertex, angle weighted
    std::shared_ptr<LevelBvh> bvh; // for ray casting, AO and cavity (null if not built)
    Aabb bounds;
};

// Prepares `source` (which must outlive the result): normals, bounds, and the BVH if
// `withBvh`. False with `error` set if a face corner is out of range.
bool buildSourceSurface(const Mesh& source, bool withBvh, SourceSurface& out, std::string& error);

// Whether the Subdivision method applies: `source` has `target`'s faces and corners.
bool sharesTopology(const TargetSurface& target, const Mesh& source);

struct SourcePoint {
    bool hit = false;
    Vec3 position;
    Vec3 normal;     // unit, interpolated
    Vec3 faceNormal; // unit, the geometric normal of the source triangle
};

SourcePoint correspondBySubdivision(const TargetSurface& target, const SourceSurface& source,
                                    const TargetSample& sample);
SourcePoint correspondByRay(const SourceSurface& source, const TargetSample& sample, float searchDistance,
                            SampleChoice choice);

// Mudbox's "Best Guess" search distance, from the bounding boxes of the two surfaces:
// 1.5 times the largest difference between corresponding box faces, and at least 2 % of
// the target box's diagonal (boxes say nothing about detail inside them: a smoothed
// target shrinks most at its extraordinary vertices, not at its box faces).
float bestGuessSearchDistance(const Aabb& target, const Aabb& source);

} // namespace cumadh::bake
