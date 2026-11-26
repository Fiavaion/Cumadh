#include "sculpt/ops/knife_op.h"

#include "core/mesh/mesh.h"

#include <cmath>

namespace cumadh::sculpt {

void KnifeOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const Vec3 n = input.dab.averageNormal;
    const Vec3 along = input.dab.strokeDirection;
    const float cut = (input.dab.invert ? 1.0f : -1.0f) * input.dab.radius * kDepth;
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        const Vec3 p = input.level.positions[input.vertices[i]];
        Vec3 offset = p - input.dab.centre;
        offset -= n * dot(offset, n);
        offset -= along * dot(offset, along);
        const float w = input.weights[i];
        positions[i] = p + n * (cut * w) - offset * std::fmin(1.0f, kPinch * w);
    }
}

} // namespace cumadh::sculpt
