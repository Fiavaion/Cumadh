#pragma once

// The Pinch brush (MUDBOX_PARITY §3 table, "Pinch: Pulls vertices toward stroke centre
// line"; Ctrl inverts, §3 "Invert (Ctrl while sculpting)").
//
// The stroke's centre line at a dab is the line through the dab's centre along the
// stroke's direction (WorldDab::strokeDirection). Each vertex moves toward that line
// within the plane of the dab's average normal: its offset from the centre, less the
// parts along the stroke and along the normal, shrinks by t = min(1, kGain x weight).
// The surface's height is kept, so on a ridge the flanks close in and the crest turns
// sharp; on a curved surface the flanks, being below the dab's plane, sink a little as
// they gather, which reads as a pinched crease. A dab that did not move (a click) has
// no direction and pulls toward its centre point. Ctrl pushes away from the line.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class PinchOp final : public BrushOp {
  public:
    static constexpr float kGain = 0.5f;

    BrushKind kind() const override { return BrushKind::Pinch; }
    float saturationWeight() const override { return 1.0f / kGain; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
