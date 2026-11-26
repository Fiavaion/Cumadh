#pragma once

// The Bulge brush (MUDBOX_PARITY §3 table, "Bulge: Inflates along vertex normals";
// Ctrl inverts).
//
// Each vertex moves along its own normal (Sculpt moves the whole dab along the average
// normal) by weight x radius x kRate, Sculpt's rate. On a flat area the two agree; on a
// curved one the vertex normals fan out, so Bulge swells forms (a cylinder grows
// rounder, a crease opens) where Sculpt shifts them. Ctrl deflates.

#include "sculpt/ops/brush_op.h"

namespace cumadh::sculpt {

class BulgeOp final : public BrushOp {
  public:
    static constexpr float kRate = 0.1f;

    BrushKind kind() const override { return BrushKind::Bulge; }
    bool needsVertexNormals() const override { return true; }
    void apply(const BrushInput& input, std::span<Vec3> positions) const override;
};

} // namespace cumadh::sculpt
