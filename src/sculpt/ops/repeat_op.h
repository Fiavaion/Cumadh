#pragma once

// The Repeat brush (MUDBOX_PARITY §3 table, "Repeat: Re-applies stamp at spacing";
// Ctrl inverts).
//
// Repeat presses the same impression again and again along the stroke, each a spacing
// apart: its preset's spacing is 2 radii (defaultBrushPreset), so the impressions sit
// side by side instead of blending into a line as Sculpt's do. The impression is the
// falloff times the brush's stamp (§5; the default preset's is "Crater", following the
// stroke): each dab raises the surface along its average normal by weight x radius x
// kRate, three times Sculpt's rate since a vertex sees one dab instead of about twenty.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class RepeatOp final : public BrushOp {
  public:
    static constexpr float kRate = 0.3f;

    BrushKind kind() const override { return BrushKind::Repeat; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
