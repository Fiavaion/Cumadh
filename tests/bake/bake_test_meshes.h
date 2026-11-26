#pragma once

// Procedural meshes with UVs for the map extraction tests (src/bake) and the vector
// displacement validation assets (tools/vdm_validate.py, PRD M4).

#include "bake/baked_tile.h"
#include "core/math/vec.h"
#include "core/mesh/mesh.h"
#include "core/multires/multires_mesh.h"

#include <cstdint>
#include <functional>

namespace cumadh::bake::testing {

// An n x n grid of quads in the z = 0 plane over [0, size]^2, counter-clockwise seen
// from +Z, with UV = (x, y) / size + (uOffset, vOffset) per corner: u along +X, v along +Y.
Mesh uvPlane(uint32_t n, float size, float uOffset = 0.0f, float vOffset = 0.0f);

// makeQuadSphere(n) (the unit sphere's cube-like quads) with a 3 x 2 atlas of its six
// sides as UV islands in tile 1001 (gaps between islands, seams along the cube's edges,
// no island mirrored).
Mesh uvQuadSphere(uint32_t n);

// The validation asset (PRD M4 "a known test asset"): uvQuadSphere(3) subdivided to
// `levels`, with detail on the top level that moves vertices both along and across the
// surface, so a map that ignores either direction fails the 0.5 % criterion.
MultiresMesh vdmAsset(uint32_t levels);

// Bilinear lookup of a 3-channel tile at `uv` (texel centres at (i + 0.5) / size,
// clamped at the borders): how a renderer's linear image texture reads the map.
Vec3 sampleBilinear(const BakedTile& image, Vec2 uv);

} // namespace cumadh::bake::testing
