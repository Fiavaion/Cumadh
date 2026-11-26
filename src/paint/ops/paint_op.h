#pragma once

// Paint operators (ADR-019): what a brush puts on each texel a dab reaches. The stroke
// (paint_stroke.h) finds the texels and their weights
//     w = falloff(d / r) x dab strength x stamp x stencil x weightFactor(texel)
// and then, per texel t of the layer:
//   - an accumulating op (Airbrush):   t = paintOver(t, c, c.a x w), every dab;
//   - a capped op (all others):        m = max(m, w) over the stroke (the stroke mask),
//                                      t = paintOver(t0, c, c.a x m),
//     where t0 is the texel when the stroke began and c = source(texel); an erasing op
//     (Paint Erase) instead keeps t0's colour and sets its alpha to t0.a x (1 - m).
// A capped stroke therefore never puts down more than its strength (MUDBOX_PARITY §9
// "opacity"), however often its dabs overlap; the Airbrush builds up (§9 "flow").
//
// weightFactor and source run on the pool's threads, many texels at once: they must
// only read. prepareDab runs on the stroke's thread before each dab and may cache.

#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "paint/paint_settings.h"
#include "paint/texture_format.h"
#include "paint/tiled_texture.h"

#include <memory>
#include <span>

namespace cumadh::paint {

// One dab in world space.
struct PaintDab {
    Vec3 centre;
    float radius = 0.0f;   // world units
    float strength = 0.0f; // 0..1, pressure included
    // Area-weighted over the faces the dab reaches.
    Vec3 averageNormal;
    Vec3 averagePosition;
    Vec2 viewportPixels{1.0f, 1.0f};
};

// A texel being painted: its point on the surface and its UV (texel centre).
struct TexelPoint {
    Vec3 world;
    Vec3 normal; // the triangle's unit geometric normal
    Vec2 uv;     // global UV (UDIM tiles at integer offsets)
};

// The layer as it was when the stroke began (for Clone, which must not copy paint the
// stroke itself just put down).
class StrokeStartTiles {
  public:
    virtual ~StrokeStartTiles() = default;
    virtual const TiledTexture& texture() const = 0;
    // The tile at the stroke's start; null where it was unallocated (all zero).
    virtual const Tile* tileAtStrokeStart(TileKey key) const = 0;
};

class PaintOp {
  public:
    virtual ~PaintOp() = default;
    virtual PaintBrushKind kind() const = 0;
    virtual bool accumulates() const { return false; }
    virtual bool erases() const { return false; }
    // Whether weightFactor is anything but 1 (so the stroke can skip calling it).
    virtual bool weighs() const { return false; }
    // Whether the op's colour and weight at a texel depend on nothing a dab sets (no
    // prepareDab state, no weightFactor): then a capped stroke may resolve all the dabs of
    // a batch in one pass per texel (paint_stroke.h "Batches").
    virtual bool resolvesPerBatch() const { return false; }

    // Before a dab's texels are shared out: `tiles` are the tiles the dab may write.
    virtual void prepareDab(const PaintDab& /*dab*/, std::span<const TileKey> /*tiles*/,
                            const StrokeStartTiles& /*start*/) {}
    // A factor in [0, 1] on the texel's weight.
    virtual float weightFactor(const TexelPoint& /*texel*/) const { return 1.0f; }
    // The colour put on the texel (linear) and its coverage in [0, 1].
    virtual Rgba source(const TexelPoint& texel) const = 0;
};

// The operator of `settings.brush`, for strokes seen through `camera` on a texture of
// `side` texels per UDIM tile.
std::unique_ptr<PaintOp> makePaintOp(const PaintSettings& settings, const Camera& camera, int side);

} // namespace cumadh::paint
