#pragma once

// The Spray brush (MUDBOX_PARITY §3 table, "Spray: Randomised dabs within radius";
// Ctrl inverts).
//
// The stroke engine replaces each dab of the stroke by kScatter smaller dabs at random
// points of its disc (StrokeEngine::scatter: radius 0.25-0.5 and strength 0.5-1 times
// the dab's, from a generator seeded by the stroke's first dab, so a stroke replays
// exactly). Each of those raises the surface as a Sculpt dab does, along the dab's
// average normal by weight x radius x kRate, at six times Sculpt's rate: a vertex sees
// one or two scattered dabs where a Sculpt stroke gives it about twenty. The result is
// a scatter of bumps along the stroke. Each scattered dab presses the brush's stamp
// (§5; the default preset's is "Round Soft", turned at random).

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class SprayOp final : public BrushOp {
  public:
    static constexpr float kRate = 0.6f;
    static constexpr int kScatter = 3;

    BrushKind kind() const override { return BrushKind::Spray; }
    int scatterCount() const override { return kScatter; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
