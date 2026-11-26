#pragma once

// Mesh triangles in texel space: the geometry shared by the UV coverage map
// (uv_coverage.h) and the dab rasteriser (dab_texels.h), ADR-019.
//
// Faces are fan-triangulated from their first corner, as for display and ray casts
// (core/mesh/triangulate.h), with their per-corner UVs (Mesh::uvs). A triangle belongs
// to the UDIM tile holding its UV centroid (floor of u and v); UV islands are expected
// not to cross UDIM borders, and the part of a triangle that does is clipped away.
//
// Texel space of a UDIM tile u0 + 10 v0 at `side` texels: X = (u - u0) x side to the
// right, Y = (v0 + 1 - v) x side downwards, so texel (x, y) (top row first) covers
// [x, x + 1) x [y, y + 1) and has its centre at (x + 0.5, y + 0.5).
//
// The inside test is the one predicate everything uses: with the edge functions
//     e0 = edge(t1, t2, P),  e1 = edge(t2, t0, P),  e2 = edge(t0, t1, P),
//     edge(a, b, P) = (b.x - a.x)(P.y - a.y) - (b.y - a.y)(P.x - a.x),
// and their sum `area` (twice the signed area), a texel centre P is inside when every
// e_i has the sign of `area` or is 0 (edges and corners included, so a texel on an edge
// shared by two triangles is inside both; the rasteriser keeps the first). Its
// barycentric weights are e_i / area. Degenerate triangles (area 0 in texel space) have
// no texels.
//
// Not the same rasteriser as bake/uv_raster.h, on purpose (M4 review F6): see there. This one
// must stay in float with these exact expressions, because shaders/paint_dab.comp repeats
// them for the GPU painter (ADR-023 (b)); the bake's supersampled, conservative,
// double-precision coverage would not match it.

#include "core/math/vec.h"

#include <cstdint>
#include <vector>

namespace cumadh {
struct Mesh;
}

namespace cumadh::paint {

struct UvTriangle {
    uint32_t face = 0;
    int udim = 0;      // the UDIM tile it is painted in
    Vec2 t[3];         // corners in that tile's texel space
    Vec3 p[3];         // corners in world space
    Vec3 normal;       // unit geometric normal (winding order), zero if degenerate in space
    float area = 0.0f; // e0 + e1 + e2, never 0
};

struct Barycentric {
    float w0 = 0.0f;
    float w1 = 0.0f;
    float w2 = 0.0f;
};

// Inclusive-exclusive texel rectangle [x0, x1) x [y0, y1).
struct TexelRect {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;

    bool empty() const { return x0 >= x1 || y0 >= y1; }
};

// The UDIM tile holding `uv` (0 if none: u < 0 or >= 10, v < 0, past 9999).
int udimOf(Vec2 uv);
// UV `uv` in the texel space of UDIM tile `udim` at `side` texels.
Vec2 toTexelSpace(Vec2 uv, int udim, int side);
// The global UV of texel-space point `t` of UDIM tile `udim`.
Vec2 toUv(Vec2 t, int udim, int side);

// Appends the fan triangles of `face` (skipping those degenerate in texel space or
// outside every UDIM tile). The mesh must have UVs.
void appendFaceTriangles(const Mesh& mesh, uint32_t face, int side, std::vector<UvTriangle>& out);
// Only the texel-space corners and UDIM, for coverage (no world positions).
bool faceTriangleTexels(const Mesh& mesh, uint32_t face, uint32_t fanIndex, int side, int& udim, Vec2 t[3]);

// The texels whose centres can lie within `padding` texels of the triangle, clipped to
// the tile [0, side)^2.
TexelRect texelBounds(const Vec2 t[3], int padding, int side);

// The inside test above for texel (x, y); fills `weights` when inside.
bool texelInside(const Vec2 t[3], float area, int x, int y, Barycentric& weights);
// Twice the signed texel-space area of t (the sum of the edge functions).
float signedArea2(const Vec2 t[3]);

// The point of the triangle nearest texel (x, y)'s centre: its squared distance in
// texels, and its barycentric weights (all in [0, 1]).
float nearestOnTriangle(const Vec2 t[3], int x, int y, Barycentric& weights);

// The world position at barycentric `w`.
inline Vec3 interpolate(const UvTriangle& tri, const Barycentric& w) {
    return tri.p[0] * w.w0 + tri.p[1] * w.w1 + tri.p[2] * w.w2;
}

} // namespace cumadh::paint
