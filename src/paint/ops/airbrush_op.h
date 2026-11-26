#pragma once

// MUDBOX_PARITY §9 "Airbrush" and "flow": the brush colour laid on dab after dab, each
// at flow x weight (the preset's Strength is the flow), with no cap: where dabs overlap
// the paint builds up towards the full colour, as a spray does (paint_op.h).

#include "paint/ops/paint_op.h"

namespace cumadh::paint {

class AirbrushOp final : public PaintOp {
  public:
    explicit AirbrushOp(const Rgba& colour) : m_colour{colour.r, colour.g, colour.b, 1.0f} {}
    PaintBrushKind kind() const override { return PaintBrushKind::Airbrush; }
    bool accumulates() const override { return true; }
    Rgba source(const TexelPoint& /*texel*/) const override { return m_colour; }

  private:
    Rgba m_colour;
};

} // namespace cumadh::paint
