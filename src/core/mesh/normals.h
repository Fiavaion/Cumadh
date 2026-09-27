#pragma once

// Per-vertex normals for display and sculpting.

#include "core/math/vec.h"

#include <cstdint>
#include <vector>

namespace cre {

struct Mesh;

// Area-weighted vertex normals: every polygon adds its normal, scaled by its area, to
// each of its vertices, and the sums are normalised. Large faces therefore dominate
// small ones, which keeps normals stable on meshes with uneven density.
//
// A polygon's normal comes from Newell's method, which handles non-planar quads and
// n-gons and gives a vector whose length is twice the polygon's area. Faces are wound
// counter-clockwise when seen from the front (the OBJ convention).
//
// Vertices used by no face, or only by zero-area faces, get the zero vector.
std::vector<Vec3> computeVertexNormals(const Mesh& mesh);

// The Newell normal of a polygon: perpendicular to it, length = 2 * area.
Vec3 polygonNormalTimesTwoArea(const Mesh& mesh, uint32_t face);

} // namespace cre
