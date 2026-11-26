#pragma once

// Per-vertex normals: the one definition the viewport, the vertex patches and the bake
// (MikkTSpace and the bake's surfaces, ADR-016) all use, so a baked normal map previews
// exactly as it was baked (ADR-018).

#include "core/math/vec.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cumadh {

struct Mesh;

// Angle-weighted vertex normals (Thuermer and Wuethrich 1998), the weighting Blender,
// xNormal and the MikkTSpace reference bakers use: every polygon adds its unit normal,
// scaled by its angle at the vertex, to each of its vertices, in ascending face order,
// and the sums are divided by their length. The result does not depend on how a polygon
// is split into triangles or how finely the faces around a vertex are cut.
//
// A polygon's normal comes from Newell's method, which handles non-planar quads and
// n-gons. Faces are wound counter-clockwise when seen from the front (the OBJ
// convention).
//
// Vertices used by no face, or only by zero-area faces, get the zero vector.
std::vector<Vec3> computeVertexNormals(const Mesh& mesh);
// The same for `mesh`'s faces placed at `positions` (one per vertex of `mesh`) instead of
// at mesh.positions: a subdivision level's smoothed surface shares its topology.
std::vector<Vec3> computeVertexNormals(const Mesh& mesh, std::span<const Vec3> positions);

// The angle of polygon `face` at its corner `corner` (0 .. corners - 1), radians, from
// the unit edges to the previous and the next corner: the weight computeVertexNormals
// gives the face's normal there (the vertex patch, core/bvh/vertex_patch.h, uses it too).
float cornerAngle(const Mesh& mesh, std::span<const Vec3> positions, uint32_t face, std::size_t corner);

// The Newell normal of a polygon: perpendicular to it, length = 2 * area.
Vec3 polygonNormalTimesTwoArea(const Mesh& mesh, uint32_t face);
Vec3 polygonNormalTimesTwoArea(const Mesh& mesh, std::span<const Vec3> positions, uint32_t face);

} // namespace cumadh
