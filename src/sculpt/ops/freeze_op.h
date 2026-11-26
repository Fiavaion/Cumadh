#pragma once

// The Freeze brush (MUDBOX_PARITY §3 table, "Freeze: Paints mask; Ctrl erases;
// Ctrl+Shift invert"; §7 "Freeze"; ADR-014).
//
// Freeze paints the freeze mask, not positions, so it has no position operator: the
// stroke worker runs a Freeze stroke through sculpt::FreezeStroke (freeze_stroke.h),
// which gathers, weighs and writes the mask with its own undo record. This operator
// exists so every BrushKind has one (makeBrushOp); it leaves every vertex where it is.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class FreezeOp final : public BrushOp {
  public:
    BrushKind kind() const override { return BrushKind::Freeze; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
