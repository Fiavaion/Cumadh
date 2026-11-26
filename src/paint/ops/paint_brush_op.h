#pragma once

// MUDBOX_PARITY §9 "Paint Brush": the brush colour, capped at the stroke's opacity (the
// preset's Strength): overlapping dabs of one stroke never lay down more than it
// (paint_op.h, the stroke mask). A new stroke starts from the layer as it is, so a
// second stroke over the first builds up, as with a real brush loaded at that opacity.

#include "paint/ops/paint_op.h"

namespace cumadh::paint {

class PaintBrushOp final : public PaintOp {
  public:
    explicit PaintBrushOp(const Rgba& colour) : m_colour{colour.r, colour.g, colour.b, 1.0f} {}
    PaintBrushKind kind() const override { return PaintBrushKind::Paint; }
    bool resolvesPerBatch() const override { return true; }
    Rgba source(const TexelPoint& /*texel*/) const override { return m_colour; }

  private:
    Rgba m_colour;
};

} // namespace cumadh::paint
