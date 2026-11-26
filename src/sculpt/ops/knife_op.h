#pragma once

// The Knife brush (MUDBOX_PARITY §3 table, "Knife: Sharp crease along stroke"; Ctrl
// inverts).
//
// A narrow cut: the preset is small (Size 8) with the "sharp" falloff
// (defaultBrushPreset), so the weight is concentrated on the stroke's centre line. Each
// vertex sinks along the dab's average normal by weight x radius x kDepth and closes in
// toward the centre line as Pinch does, by min(1, kPinch x weight) of its distance,
// which keeps the groove's walls steep and its floor a crease rather than a trough.
// Ctrl raises a sharp ridge instead.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class KnifeOp final : public BrushOp {
  public:
    static constexpr float kDepth = 0.4f;
    static constexpr float kPinch = 0.5f;

    BrushKind kind() const override { return BrushKind::Knife; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
