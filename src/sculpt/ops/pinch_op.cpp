#include "sculpt/ops/pinch_op.h"

#include "core/mesh/mesh.h"

#include <cmath>

namespace cumadh::sculpt {

void PinchOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const Vec3 n = input.dab.averageNormal;
    const Vec3 along = input.dab.strokeDirection;
    const float sign = input.dab.invert ? -1.0f : 1.0f;
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        const Vec3 p = input.level.positions[input.vertices[i]];
        Vec3 offset = p - input.dab.centre;
        offset -= n * dot(offset, n);
        offset -= along * dot(offset, along);
        const float t = std::fmin(1.0f, kGain * input.weights[i]);
        positions[i] = p - offset * (sign * t);
    }
}

} // namespace cumadh::sculpt
