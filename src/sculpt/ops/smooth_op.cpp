#include "sculpt/ops/smooth_op.h"

#include "core/mesh/mesh.h"

#include <algorithm>

namespace cumadh::sculpt {

void SmoothOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        const Vec3 p = input.level.positions[input.vertices[i]];
        const float t = std::clamp(input.weights[i] * kGain, 0.0f, 1.0f);
        positions[i] = p + (input.neighbourMean[i] - p) * t;
    }
}

} // namespace cumadh::sculpt
