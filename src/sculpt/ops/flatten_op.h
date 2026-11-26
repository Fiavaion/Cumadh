#pragma once

// The Flatten brush (MUDBOX_PARITY §3 table, "Flatten: Projects vertices onto plane
// defined by average normal at first dab (option: per-dab); 'Plane locked at start'").
//
// The plane is the first dab's (locksPlane): through the area-weighted mean position of
// the faces under it, with their area-weighted normal (DabRegion). Every dab of the
// stroke moves each vertex toward that plane by t = min(1, kGain x weight) of its
// distance, from above and below, so a stroke leaves a planar facet. §3's per-dab
// option is not exposed yet (it is Scrape and Fill's behaviour). Ctrl (§3 "Invert")
// pushes vertices away from the plane instead.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class FlattenOp final : public BrushOp {
  public:
    static constexpr float kGain = 1.0f;

    BrushKind kind() const override { return BrushKind::Flatten; }
    float saturationWeight() const override { return 1.0f / kGain; }
    bool locksPlane() const override { return true; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
