#pragma once

// The Sculpt brush (MUDBOX_PARITY §3 table, "Sculpt: Raises surface along direction;
// Ctrl inverts"; defaults Size 15, Strength 25, defaultBrushPreset).
//
// Every vertex under the dab moves along one direction, the dab's average normal (§3
// "Direction ... Average Normal"), by
//     weight x radius x kRate
// where weight is falloff x strength (0..1). Scaling by the dab's world radius makes a
// stroke raise the same shape whatever the zoom and the mesh's size. At Strength 25,
// full pressure and the default spacing (a dab every tenth of a radius) a vertex on a
// straight stroke's centre line collects about 20 dabs at a mean falloff of about one
// half, so the stroke raises a ridge about a quarter of the radius high: a clearly
// visible line, as a default Mudbox Sculpt stroke draws. Ctrl (WorldDab::invert) digs
// in instead.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class SculptOp final : public BrushOp {
  public:
    // Height of one full-weight dab, as a fraction of the dab's radius.
    static constexpr float kRate = 0.1f;

    BrushKind kind() const override { return BrushKind::Sculpt; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
