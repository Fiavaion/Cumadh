#include "paint/ops/dry_brush_op.h"

#include <algorithm>

namespace cumadh::paint {

void DryBrushOp::prepareDab(const PaintDab& dab, std::span<const TileKey> /*tiles*/,
                            const StrokeStartTiles& /*start*/) {
    m_origin = dab.averagePosition;
    m_normal = dab.averageNormal;
    const float depth = m_depth * dab.radius;
    m_scale = depth > 0.0f ? 1.0f / depth : 0.0f;
}

float DryBrushOp::weightFactor(const TexelPoint& texel) const {
    if (m_scale == 0.0f) {
        return 0.0f;
    }
    const float height = dot(texel.world - m_origin, m_normal);
    return std::clamp(height * m_scale, 0.0f, 1.0f);
}

} // namespace cumadh::paint
