#pragma once

// The Fill brush (MUDBOX_PARITY §3 table, "Fill: Raises up to a plane above the
// surface"; Ctrl inverts).
//
// Scrape's opposite. Each dab's plane is its own: through the area-weighted mean
// position of the faces under it, with their area-weighted normal, so it lies above the
// dab's low points. Vertices below it rise toward it by t = min(1, kGain x weight) of
// their depth, and vertices above it stay: hollows fill level with the local surface.
// Ctrl scrapes instead.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class FillOp final : public BrushOp {
  public:
    static constexpr float kGain = 1.0f;

    BrushKind kind() const override { return BrushKind::Fill; }
    float saturationWeight() const override { return 1.0f / kGain; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
