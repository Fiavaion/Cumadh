#pragma once

// The texels one paint dab reaches (ADR-019), the inner loop of the 32 ms budget (PRD M4
// "8 k paint stroke latency <= 32 ms").
//
// DabTriangles::build takes the faces the dab's world sphere reaches (face_gather.h),
// fan-triangulates them with their UVs (uv_raster.h) and bins every triangle to the
// 64 x 64 tiles its texel rectangle, grown by the seam padding, overlaps. The tile list
// is ascending (TileKey order) and each tile's triangles keep their gathered order.
//
// forEachTexel then visits the texels of one tile, which needs nothing from any other
// tile, so a dab's tiles can be shared out over threads with the same result on any
// number of them:
//   1. Interior: for each of the tile's triangles in order, every texel whose centre is
//      inside it (texelInside) and not yet claimed by an earlier triangle; a texel on
//      an edge two triangles share is visited once, for the first.
//   2. Gutter (padding > 0): every texel that is not covered by the mesh's UV layout
//      (uv_coverage.h), not claimed, and within `padding` texels of one of the tile's
//      triangles is visited once, for the nearest such triangle (the earlier one on a
//      tie), at the triangle's point nearest the texel centre. This dilates paint
//      `padding` texels past every UV island border, so a seam does not show the
//      unpainted gutter through bilinear filtering or the first mip levels. A covered
//      texel is never painted this way: it belongs to its own triangle (another island
//      packed alongside), which only a dab on that triangle paints.
// The visitor receives the texel's index in the tile, its (x, y) in the UDIM tile, its
// triangle and barycentric weights (the surface point is interpolate(tri, weights)).
//
// Cost: about one texel test per texel of a triangle's bounding rectangle plus, for
// padding, a nearest-point query per uncovered texel near the island borders; at 8 k
// with a 50-pixel brush on a unit plane filling a 1080-pixel view (about 360
// texels of radius) that is some 420 k texels per dab (cumadh_paint_bench measures it).

#include "core/math/vec.h"
#include "paint/tiled_texture.h"
#include "paint/uv_coverage.h"
#include "paint/uv_raster.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace cumadh {
struct Mesh;
class WorkerPool;
} // namespace cumadh

namespace cumadh::paint {

class DabTriangles {
  public:
    // Triangles of `faces` of `level` at `side` texels per UDIM tile, binned with
    // `padding` texels around each. `pool` (may be null) builds the triangles; the
    // result is the same without it.
    void build(const Mesh& level, std::span<const uint32_t> faces, int side, int padding,
               WorkerPool* pool = nullptr);

    int side() const { return m_side; }
    int padding() const { return m_padding; }
    const std::vector<UvTriangle>& triangles() const { return m_triangles; }
    std::span<const TileKey> tiles() const { return m_tiles; }
    // The triangles binned to tile `slot` (an index into tiles()), ascending.
    std::span<const uint32_t> trianglesOf(std::size_t slot) const {
        return {m_binned.data() + m_starts[slot], m_starts[slot + 1] - m_starts[slot]};
    }

  private:
    int m_side = 0;
    int m_padding = 0;
    std::vector<UvTriangle> m_triangles;
    std::vector<TileKey> m_tiles;
    std::vector<uint32_t> m_starts; // per tile, into m_binned; one more than tiles
    std::vector<uint32_t> m_binned;

    // Scratch of build(), kept between dabs.
    struct TileRange { // a triangle's tiles, inclusive
        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
        uint8_t valid = 0;
    };
    struct UdimBounds { // the tiles a dab's triangles reach in one UDIM tile, inclusive
        int udim = 0;
        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
        std::size_t offset = 0; // its first cell in m_counts
    };
    std::vector<uint32_t> m_firstTriangle; // per face, its first triangle slot
    std::vector<TileRange> m_ranges;       // per triangle
    std::vector<UdimBounds> m_udimBounds;
    std::vector<uint32_t> m_counts; // per cell, then prefix sums
    std::vector<uint32_t> m_cursor;
};

// The dab's area-weighted plane over its triangles (the Dry Brush's plane, the stamp's
// normal): the normalised sum of the triangles' cross products, and the centroid of their
// world corners weighted by area (`fallback` when they have none).
void dabPlane(const DabTriangles& dab, Vec3 fallback, Vec3& normal, Vec3& position);

// Per-thread scratch of forEachTexel (about 100 KB): allocate one per chunk of tiles.
struct TexelScratch {
    std::array<uint64_t, kTileSide> claimed{};
    std::vector<float> nearest = std::vector<float>(kTileTexels);
    std::vector<uint32_t> nearestTriangle = std::vector<uint32_t>(kTileTexels);
    std::vector<Barycentric> nearestWeights = std::vector<Barycentric>(kTileTexels);
};

// Calls visit(int texel, int x, int y, const UvTriangle& tri, const Barycentric& w) for
// every texel of tile `slot` the dab reaches, as described above.
template <typename Visit>
void forEachTexel(const DabTriangles& dab, std::size_t slot, const UvCoverage& coverage,
                  TexelScratch& scratch, Visit&& visit) {
    const TileKey key = dab.tiles()[slot];
    const int tilesPerSide = dab.side() / kTileSide;
    const int originX = static_cast<int>(key.index) % tilesPerSide * kTileSide;
    const int originY = static_cast<int>(key.index) / tilesPerSide * kTileSide;
    const std::span<const uint32_t> triangles = dab.trianglesOf(slot);
    const std::vector<UvTriangle>& all = dab.triangles();
    scratch.claimed.fill(0);

    const auto clip = [&](const TexelRect& r) {
        return TexelRect{std::max(r.x0, originX), std::max(r.y0, originY),
                         std::min(r.x1, originX + kTileSide), std::min(r.y1, originY + kTileSide)};
    };

    // 1. Interior texels, first triangle wins.
    for (const uint32_t index : triangles) {
        const UvTriangle& tri = all[index];
        const TexelRect r = clip(texelBounds(tri.t, 0, dab.side()));
        for (int y = r.y0; y < r.y1; ++y) {
            uint64_t& row = scratch.claimed[static_cast<std::size_t>(y - originY)];
            for (int x = r.x0; x < r.x1; ++x) {
                const uint64_t bit = uint64_t{1} << (x - originX);
                Barycentric w;
                if ((row & bit) != 0 || !texelInside(tri.t, tri.area, x, y, w)) {
                    continue;
                }
                row |= bit;
                visit((y - originY) * kTileSide + (x - originX), x, y, tri, w);
            }
        }
    }
    if (dab.padding() <= 0) {
        return;
    }
    // A tile the layout covers whole (inside an island) has no gutter.
    const uint64_t* covered = coverage.tileRows(key.udim, key.index);
    if (covered != nullptr &&
        std::all_of(covered, covered + kTileSide, [](uint64_t row) { return row == ~uint64_t{0}; })) {
        return;
    }

    // 2. Gutter texels within the padding, nearest triangle wins.
    const auto limit = static_cast<float>(dab.padding()) * static_cast<float>(dab.padding());
    constexpr float kNone = std::numeric_limits<float>::infinity();
    std::fill(scratch.nearest.begin(), scratch.nearest.end(), kNone);
    bool any = false;
    for (const uint32_t index : triangles) {
        const UvTriangle& tri = all[index];
        const TexelRect r = clip(texelBounds(tri.t, dab.padding(), dab.side()));
        for (int y = r.y0; y < r.y1; ++y) {
            const int row = y - originY;
            const uint64_t blocked =
                scratch.claimed[static_cast<std::size_t>(row)] | (covered != nullptr ? covered[row] : 0);
            for (int x = r.x0; x < r.x1; ++x) {
                if ((blocked >> (x - originX) & 1u) != 0) {
                    continue;
                }
                Barycentric w;
                const float d2 = nearestOnTriangle(tri.t, x, y, w);
                const int texel = row * kTileSide + (x - originX);
                if (d2 <= limit && d2 < scratch.nearest[static_cast<std::size_t>(texel)]) {
                    scratch.nearest[static_cast<std::size_t>(texel)] = d2;
                    scratch.nearestTriangle[static_cast<std::size_t>(texel)] = index;
                    scratch.nearestWeights[static_cast<std::size_t>(texel)] = w;
                    any = true;
                }
            }
        }
    }
    if (!any) {
        return;
    }
    for (int texel = 0; texel < kTileTexels; ++texel) {
        const auto t = static_cast<std::size_t>(texel);
        if (scratch.nearest[t] != kNone) {
            visit(texel, originX + texel % kTileSide, originY + texel / kTileSide,
                  all[scratch.nearestTriangle[t]], scratch.nearestWeights[t]);
        }
    }
}

} // namespace cumadh::paint
