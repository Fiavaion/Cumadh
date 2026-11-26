#pragma once

// MUDBOX_PARITY §9 "Dry Brush": paints only the raised parts of the surface under the
// brush, as a nearly dry brush dragged over relief catches only the tops.
//
// "Raised" is measured against the dab's own surface: the area-weighted average plane
// of the faces it reaches (PaintDab::averagePosition, averageNormal), the plane the
// sculpt Flatten brush uses. A texel at height h = (p - origin) . normal above that
// plane gets the factor clamp(h / (dryDepth x radius), 0, 1): nothing at or below the
// plane (cavities, and every point of a flat area), full paint from dryDepth x radius
// up. The colour and its cap are the Paint Brush's (paint_op.h).
//
// Chosen over the angle between the surface normal and the view: that marks the parts
// facing the camera, not the raised ones, and a cavity's floor faces the camera too.

#include "paint/ops/paint_op.h"

namespace cumadh::paint {

class DryBrushOp final : public PaintOp {
  public:
    DryBrushOp(const Rgba& colour, float dryDepth)
        : m_colour{colour.r, colour.g, colour.b, 1.0f}, m_depth(dryDepth) {}
    PaintBrushKind kind() const override { return PaintBrushKind::DryBrush; }
    bool weighs() const override { return true; }
    void prepareDab(const PaintDab& dab, std::span<const TileKey> tiles,
                    const StrokeStartTiles& start) override;
    float weightFactor(const TexelPoint& texel) const override;
    Rgba source(const TexelPoint& /*texel*/) const override { return m_colour; }

  private:
    Rgba m_colour;
    float m_depth;
    Vec3 m_origin;
    Vec3 m_normal;
    float m_scale = 0.0f; // 1 / (dryDepth x radius); 0 when that is not positive
};

} // namespace cumadh::paint
