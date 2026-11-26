#pragma once

// Which texels lie inside the mesh's UV layout (ADR-019, seam padding).
//
// A texel is *covered* when its centre is inside some UV triangle of the mesh
// (texelInside, uv_raster.h, the very predicate the dab rasteriser uses). Every other
// texel is gutter. The dab rasteriser paints the gutter texels within its padding of a
// painted triangle (dilation, so bilinear filtering and mip levels do not pull unpainted
// colour across a UV seam), but never a covered texel through padding: a covered texel
// belongs to its own triangle, which may be far away on the surface (another island
// packed next to this one), and only a dab on that triangle may paint it.
//
// One bit per texel, stored per 64 x 64 tile (64 rows of 64 bits), for every UDIM tile
// the layout touches: an 8 k UDIM tile takes 8 MB. Built once per mesh level and
// texture side (the UVs change only with topology), on up to the pool's threads: each
// triangle sets its bits with an atomic OR (in std::atomic storage, copied out after),
// which does not depend on the order, so the map is the same on any number of threads.

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace cumadh {
struct Mesh;
class WorkerPool;
} // namespace cumadh

namespace cumadh::paint {

class UvCoverage {
  public:
    UvCoverage() = default;

    // The coverage of `mesh`'s UVs at `side` texels per UDIM tile (a mesh without UVs
    // covers nothing). `pool` may be null.
    static UvCoverage build(const Mesh& mesh, int side, WorkerPool* pool = nullptr);

    int side() const { return m_side; }
    // Whether texel (x, y) of UDIM tile `udim` is covered.
    bool covered(int udim, int x, int y) const {
        const auto it = m_bits.find(udim);
        if (it == m_bits.end()) {
            return false;
        }
        return (it->second[wordIndex(m_side, x, y)] >> (x % 64) & 1u) != 0;
    }
    // The 64 rows of tile `tileIndex` of UDIM tile `udim` (bit x of a row for texel x of
    // the tile's row), or null for a UDIM tile the layout does not touch (all uncovered).
    const uint64_t* tileRows(int udim, uint32_t tileIndex) const;

    std::vector<int> udims() const;
    uint64_t coveredTexels() const;
    std::size_t byteSize() const;

  private:
    // The word holding texel (x, y): its tile's 64 words, then its row.
    static std::size_t wordIndex(int side, int x, int y) {
        const auto tile = static_cast<std::size_t>((y / 64) * (side / 64) + x / 64);
        return tile * 64 + static_cast<std::size_t>(y % 64);
    }

    int m_side = 0;
    std::map<int, std::vector<uint64_t>> m_bits; // UDIM -> per tile 64 words
};

} // namespace cumadh::paint
