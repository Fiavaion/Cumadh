#pragma once

// The Smear brush (MUDBOX_PARITY §3 table, "Smear: Latches and drags surface
// tangentially"; "latches").
//
// Like Grab it latches (latchesVertices): the first dab that hits takes the vertices
// under it and their average normal, and later dabs move that same set from its latched
// positions by weight x the cursor's offset. Unlike Grab the offset loses its part
// along the latched normal first, so the surface slides along itself instead of being
// pulled out of it: details under the brush are dragged across the form. §3 names no
// inversion for Smear, so Ctrl does nothing.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class SmearOp final : public BrushOp {
  public:
    BrushKind kind() const override { return BrushKind::Smear; }
    bool latchesVertices() const override { return true; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
