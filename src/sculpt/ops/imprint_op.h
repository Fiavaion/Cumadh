#pragma once

// The Imprint brush (MUDBOX_PARITY §3 table, "Imprint: Single stamped impression on
// click"; Ctrl inverts).
//
// One impression per stroke (pressesOnce): a click gives the stroke sampler's single
// dab, and only the first dab that hits is applied if the pen moves. Stamps are M3
// (§5), so the impression is the falloff's shape, raised along the dab's average normal
// by weight x radius x kDepth (at Strength 25 the centre rises an eighth of the
// radius). Ctrl presses it in. Mudbox's drag-to-size the impression needs stamps and is
// M3.

#include "sculpt/ops/brush_op.h"

namespace cre::sculpt {

class ImprintOp final : public BrushOp {
  public:
    static constexpr float kDepth = 0.5f;

    BrushKind kind() const override { return BrushKind::Imprint; }
    bool pressesOnce() const override { return true; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cre::sculpt
