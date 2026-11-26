#pragma once

// The Grab brush (MUDBOX_PARITY §3 table, "Grab: Latches vertices on press, moves them
// with cursor in screen plane or along normal; must latch — no re-gather during drag";
// ARCHITECTURE §3 "Grab-class brushes latch the vertex set on stroke start").
//
// On the stroke's first dab that hits the surface the engine gathers the vertices under
// it, weighs them (falloff x strength) and keeps them with their positions then; later
// dabs gather nothing. Each dab moves every latched vertex from its latched position by
// weight x the cursor's offset since the latch, measured in the view plane through the
// latched point (WorldDab::grabOffset), so the grabbed centre follows the cursor at
// Strength 100 and the surround follows by its falloff. The "along normal" mode of §3
// and Ctrl are not implemented: §3 names no inversion for Grab.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class GrabOp final : public BrushOp {
  public:
    BrushKind kind() const override { return BrushKind::Grab; }
    bool latchesVertices() const override { return true; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
