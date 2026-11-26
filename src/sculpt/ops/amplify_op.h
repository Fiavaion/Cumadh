#pragma once

// The Amplify brush (MUDBOX_PARITY §3 table, "Amplify: Exaggerates existing detail
// (difference from smoothed)"; Ctrl inverts).
//
// Smooth moves a vertex toward the mean of its neighbours; Amplify moves it away, by
// kGain x weight of its difference from that mean (the umbrella Laplacian, the detail a
// smoothing step would remove): p' = p + (p - mean) x kGain x weight. Ridges get
// sharper and grooves deeper, and a smooth area is barely touched. The umbrella detail
// of a form several edges wide is small, so it takes a gain of 1 for a default stroke
// (Strength 25) to show on the golden sphere's Sculpt ridge; detail one edge wide
// grows fastest, which is why Amplify is a brush for short passes. Ctrl smooths instead
// (half as fast as Smooth).

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class AmplifyOp final : public BrushOp {
  public:
    static constexpr float kGain = 1.0f;

    BrushKind kind() const override { return BrushKind::Amplify; }
    bool needsNeighbours() const override { return true; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
