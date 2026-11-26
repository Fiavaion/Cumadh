#pragma once

// The Contrast brush (MUDBOX_PARITY §3 table, "Contrast: Increases delta between high
// and low"; Ctrl inverts).
//
// Each dab measures heights from its own plane (the area-weighted mean position and
// normal of the faces under it, as Scrape and Fill): the high points are above it and
// the low points below. Every vertex's height is scaled by 1 + kGain x weight, so highs
// rise and lows sink. Amplify works on the finest detail (a vertex against its
// neighbours); Contrast works at the dab's scale (the forms under the whole brush).
// Ctrl lowers the contrast: heights shrink toward the plane.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class ContrastOp final : public BrushOp {
  public:
    static constexpr float kGain = 0.5f;

    BrushKind kind() const override { return BrushKind::Contrast; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
