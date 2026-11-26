#pragma once

// MUDBOX_PARITY §9 "Clone": paints each texel with the layer's own paint from another
// place, at a fixed offset in UV space (PaintSettings::cloneOffset): the texel at UV p
// takes the colour and alpha found at p + offset (bilinear between texel centres, the
// border texel held at a UDIM tile's edge, transparent outside every UDIM tile). The
// result is laid on capped like the Paint Brush's colour (paint_op.h), with the
// source's alpha as its coverage.
//
// The source is the layer as it was when the stroke began (StrokeStartTiles): a stroke
// whose offset leads into its own fresh paint copies what was there before, never what
// it has just painted (which would smear the copy along the stroke). The tiles a dab
// reads are copied the first time a dab needs them (prepareDab, on the stroke's thread);
// the texel lookups on the pool only read those copies.
//
// Why UV space: it needs nothing outside the layer and copies texels exactly (an offset
// of whole texels reproduces the source bit for bit at 8 bits). Mudbox's own Clone is
// usually described with a source point picked on screen; the app can turn such a pick
// into this offset (two surface points' UVs) when the tool's UI lands (docs/STATUS.md).

#include "paint/ops/paint_op.h"
#include "paint/tile.h"

#include <map>
#include <memory>
#include <vector>

namespace cumadh::paint {

// The tiles a Clone dab over `tiles` may read (with their bilinear neighbours), at `offset`
// in UV space on a texture of `side` texels per UDIM tile, appended to `out` (repeats
// possible). CloneOp::prepareDab copies their stroke-start state; the GPU painter
// (gpu_paint_stroke.h) gives the shader their slots.
void cloneSourceKeys(std::span<const TileKey> tiles, Vec2 offset, int side, std::vector<TileKey>& out);

class CloneOp final : public PaintOp {
  public:
    CloneOp(Vec2 offset, int side) : m_offset(offset), m_side(side) {}
    PaintBrushKind kind() const override { return PaintBrushKind::Clone; }
    void prepareDab(const PaintDab& dab, std::span<const TileKey> tiles,
                    const StrokeStartTiles& start) override;
    Rgba source(const TexelPoint& texel) const override;

  private:
    Rgba fetch(int udim, int x, int y) const;
    void cache(TileKey key, const StrokeStartTiles& start);

    Vec2 m_offset;
    int m_side;
    int m_tilesPerSide = 0;
    // The stroke-start copies read so far; null for a tile that was empty.
    std::map<TileKey, std::shared_ptr<const Tile>> m_sources;
    std::vector<TileKey> m_keys; // scratch of prepareDab
};

} // namespace cumadh::paint
