#pragma once

// The Smooth brush (MUDBOX_PARITY §3 table, "Smooth: Laplacian-style relax weighted by
// falloff; preserves volume moderately"; also on Shift while another brush is chosen,
// §3 "Smooth on Shift", §8).
//
// Each vertex under the dab moves toward the mean of its edge neighbours (the umbrella
// Laplacian): p' = p + t x (mean - p), t = min(1, kGain x weight), weight = falloff x
// strength. One umbrella step only removes detail a few edges wide, so a dense level
// smooths more slowly than a coarse one for the same brush; kGain = 2 makes a default
// stroke (Strength 25) flatten a Sculpt ridge of the same size in one pass on the
// level-3 sphere of the golden test (6 edges wide), and saturates at Strength 50.
// The means are of the final positions, in world space. On a multires level that is the
// right space: ADR-008's tangent frames are not smooth from vertex to vertex, so offsets
// in different vertices' frames must not be averaged with each other; the stroke engine
// writes the smoothed positions through setPositions, which turns them back into
// offsets in each vertex's own frame. Volume: an umbrella step shrinks a surface by
// about its curvature times the squared edge length, so on a dense level a stroke
// relaxes detail and barely moves the form (the "moderate" of §3). There is no Ctrl
// inversion: §3 names none for Smooth.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class SmoothOp final : public BrushOp {
  public:
    static constexpr float kGain = 2.0f;

    BrushKind kind() const override { return BrushKind::Smooth; }
    float saturationWeight() const override { return 1.0f / kGain; }
    bool needsNeighbours() const override { return true; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
