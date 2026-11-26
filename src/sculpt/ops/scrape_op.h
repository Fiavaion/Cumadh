#pragma once

// The Scrape brush (MUDBOX_PARITY §3 table, "Scrape: Cuts down to a plane below the
// surface"; Ctrl inverts).
//
// Each dab's plane is its own: through the area-weighted mean position of the faces
// under it, with their area-weighted normal. That plane lies below the dab's high
// points; vertices above it move down toward it by t = min(1, kGain x weight) of their
// height, and vertices below it stay. So peaks are shaved off level with the local
// surface and hollows are left. Ctrl scrapes the other way: it fills (Fill's
// behaviour).

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class ScrapeOp final : public BrushOp {
  public:
    static constexpr float kGain = 1.0f;

    BrushKind kind() const override { return BrushKind::Scrape; }
    float saturationWeight() const override { return 1.0f / kGain; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
