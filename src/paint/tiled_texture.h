#pragma once

// A sparse, tiled, UDIM-aware paint texture (PRD M4 "UV-based painting at 4 k / 8 k;
// UDIM aware"; ADR-019).
//
// UV space is cut into UDIM tiles (ADR-015: tile 1001 + u + 10 v covers
// [u, u + 1) x [v, v + 1), u in 0..9). Every UDIM tile that holds paint is a square
// image of `side` x `side` texels (a power of two, 512-8192: MUDBOX_PARITY §9 "texture
// size on layer creation (512-8192)"), itself cut into 64 x 64 tiles, each allocated on
// its first write. Texel (x, y) of a UDIM tile, top row first like cre::Image, has its
// centre at local UV ((x + 0.5) / side, 1 - (y + 0.5) / side), so UV v points up and
// image rows go down, as every texture file stores them.
//
// A TileKey names one 64 x 64 tile: the UDIM number, and the tile's index
// ty x tilesPerSide() + tx in its UDIM tile. Keys order by UDIM, then index; every list
// of keys here is in that order, which is what makes compositing and undo deterministic.
//
// Memory: an 8 k RGBA 8-bit UDIM tile is 256 MB fully painted; a layer painted over a
// tenth of it holds a tenth of that (plus 8 bytes per unallocated tile).
//
// Not thread-safe for allocation (obtain, put): the stroke allocates the tiles a dab
// needs before sharing their texels out over threads (paint_stroke.h).

#include "paint/tile.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace cre::paint {

inline constexpr int kFirstUdim = 1001;
inline constexpr int kLastUdim = 9999;

struct TileKey {
    int32_t udim = kFirstUdim;
    uint32_t index = 0;

    friend auto operator<=>(const TileKey&, const TileKey&) = default;
};

// Whether `udim` is a UDIM tile number (1001-9999 with u = (udim - 1001) % 10 any).
bool validUdim(int udim);
// The UDIM tile holding UV `uv`'s integer cell, or 0 outside 1001-9999.
int udimOfCell(int u, int v);

class TiledTexture {
  public:
    static constexpr int kMinSide = 512;
    static constexpr int kMaxSide = 8192;

    // An empty texture; `format` must be validFormat and `side` validSide.
    TiledTexture(const TextureFormat& format, int side);
    // Moved, never copied by accident (a layer is hundreds of megabytes); copy tiles with
    // put() where a copy is meant.
    TiledTexture(const TiledTexture&) = delete;
    TiledTexture& operator=(const TiledTexture&) = delete;
    TiledTexture(TiledTexture&&) = default;
    TiledTexture& operator=(TiledTexture&&) = default;

    static bool validSide(int side);

    const TextureFormat& format() const { return m_format; }
    int side() const { return m_side; }
    int tilesPerSide() const { return m_side / kTileSide; }
    uint32_t tilesPerUdim() const { return static_cast<uint32_t>(tilesPerSide() * tilesPerSide()); }

    // The tile, or null when it was never written (all zero).
    const Tile* find(TileKey key) const;
    Tile* find(TileKey key);
    // The tile, allocated (all zero) if it was not.
    Tile& obtain(TileKey key);
    // Replaces the tile (a copy of `tile`, or none when null).
    void put(TileKey key, const Tile* tile);

    // Every allocated tile, ascending.
    std::vector<TileKey> keys() const;
    // The UDIM tiles with at least one allocated tile, ascending.
    std::vector<int> udims() const;
    std::size_t byteSize() const;

    // Texel (x, y) of UDIM tile `udim` (zero where unallocated).
    Rgba texel(int udim, int x, int y) const;

    // The same paint: same format and side, and equal content tile by tile (a missing
    // tile equals an all-zero one).
    friend bool sameContent(const TiledTexture& a, const TiledTexture& b);

  private:
    std::vector<std::unique_ptr<Tile>>* grid(int udim);
    const std::vector<std::unique_ptr<Tile>>* grid(int udim) const;

    TextureFormat m_format;
    int m_side = kMinSide;
    std::map<int, std::vector<std::unique_ptr<Tile>>> m_udims; // UDIM -> tiles by index
};

} // namespace cre::paint
