#pragma once

// Texel rasterisation of the target's UV layout, one UDIM tile at a time (MUDBOX_PARITY
// §6 "image size (512-8192, UDIM per tile)", "antialiasing (1x/2x/4x)"; RESEARCH §3.3
// "UV-space rasterisation with conservative coverage; UDIM tile support").
//
// Each texel is sampled at n x n points of its square (supersampling; Mudbox's
// antialiasing 1x / 2x / 4x is n = 1, 2, 4), at (x + (i + 0.5) / n, y + (j + 0.5) / n)
// in texel units, where (x, y) is its top-left corner (baked_tile.h for the axes). A
// sample belongs to the first triangle, in triangle order, whose UV triangle contains it
// (edges included), so overlapping UVs resolve the same way every time.
//
// Conservative coverage: a texel that a UV triangle touches but none of its samples
// lands in (a sliver thinner than a texel, an island's border) still gets one sample:
// the point of the first such triangle nearest the texel's centre. So no texel a
// triangle crosses stays empty, which is what keeps islands from losing their rims
// before padding.
//
// Triangles are binned by tile and by 8 x 8 texel cells, so a texel tests only the
// triangles near it. Rasterising reads nothing but the UVs, so every texel can be
// sampled on any thread.
//
// Not the same rasteriser as paint/uv_raster.h, on purpose (M4 review F6 looked at merging
// them): this one samples n x n points per texel in double precision and gives every texel a
// triangle touches a sample (conservative coverage, nearest point), which a map needs so no
// island loses its rim before padding; the paint one tests texel centres only, in float,
// with the expressions the GPU paint shader repeats bit for bit (ADR-023), first triangle
// wins, plus a separate nearest-triangle padding. Either rule in the other's place would
// change every bake golden or break the GPU's equality with the CPU paint reference.

#include "bake/baked_tile.h"
#include "core/math/vec.h"

#include <cstdint>
#include <vector>

namespace cre::bake {

struct TargetSurface;

// The tiles any target triangle has its UV centroid in, by UDIM number ascending.
// Triangles with a centroid at u < 0, u >= 10 or v < 0 belong to no tile.
std::vector<UdimCoordinates> tilesTouched(const TargetSurface& surface);

// A sample of a texel: a target triangle and barycentric weights of its three corners.
struct TexelSample {
    uint32_t triangle = 0;
    Vec3 bary;
};

class TileRaster {
  public:
    TileRaster(const TargetSurface& surface, UdimCoordinates tile, uint32_t width, uint32_t height);

    // Appends texel (x, y)'s samples to `out` (up to n * n of them, one with
    // conservative coverage). False, appending nothing, if no triangle touches it.
    bool texelSamples(uint32_t x, uint32_t y, uint32_t supersampling, std::vector<TexelSample>& out) const;

    uint32_t triangleCount() const { return static_cast<uint32_t>(m_triangles.size()); }

  private:
    struct Triangle {
        uint32_t index; // in the target surface
        double x[3];    // the UV triangle in texel units of this tile
        double y[3];
    };
    static constexpr uint32_t kCell = 8;

    const Triangle* containing(double x, double y, uint32_t cell, Vec3& bary) const;

    uint32_t m_width;
    uint32_t m_height;
    uint32_t m_cellsX;
    uint32_t m_cellsY;
    std::vector<Triangle> m_triangles;  // those whose UV box overlaps the tile, in order
    std::vector<uint32_t> m_cellStarts; // compressed rows: cell -> entries of m_cellItems
    std::vector<uint32_t> m_cellItems;  // indices into m_triangles, ascending per cell
};

} // namespace cre::bake
