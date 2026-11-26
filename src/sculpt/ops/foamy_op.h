#pragma once

// The Foamy brush (MUDBOX_PARITY §3 table, "Foamy: Soft, inflated build-up along
// normals"; Ctrl inverts).
//
// Each vertex rises along its own normal (inflating, where Sculpt moves the whole dab
// along one direction) by weight x radius x kRate, Sculpt's rate, and relaxes
// toward its neighbours' mean by min(1, kRelax x weight), as Smooth does. The relaxing
// is the "soft": build-up stays rounded and free of the dab-by-dab ripples a raw
// displacement leaves. Ctrl deflates (with the same relaxing).

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class FoamyOp final : public BrushOp {
  public:
    static constexpr float kRate = 0.1f;
    static constexpr float kRelax = 0.25f;

    BrushKind kind() const override { return BrushKind::Foamy; }
    bool needsNeighbours() const override { return true; }
    bool needsVertexNormals() const override { return true; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
