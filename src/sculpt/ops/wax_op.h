#pragma once

// The Wax brush (MUDBOX_PARITY §3 table, "Wax: Builds up clay-like with a soft cap;
// blends into existing surface"; Ctrl inverts).
//
// A cap plane lies kCap x radius above the dab's plane (the area-weighted mean position
// and normal of the faces under it). Each vertex below the cap rises along the plane's
// normal by weight x radius x kRate, slowed in proportion as it nears the cap:
//     rise = weight x radius x kRate x clamp(gap / (kCap x radius), 0, 1)
// where gap is its distance below the cap. Vertices at or above the cap stay. So the
// hollows and the edge of the dab fill first and the top levels off (the clay-like
// plateau), and because the cap follows the surface as it rises, stroke over stroke
// builds layer on layer. Ctrl mirrors it: the cap lies below and the surface is carved
// down to it.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class WaxOp final : public BrushOp {
  public:
    static constexpr float kRate = 0.1f;
    static constexpr float kCap = 0.1f;

    BrushKind kind() const override { return BrushKind::Wax; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
