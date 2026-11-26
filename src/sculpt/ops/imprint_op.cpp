#include "sculpt/ops/imprint_op.h"

#include "core/mesh/mesh.h"

namespace cumadh::sculpt {

void ImprintOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const float sign = input.dab.invert ? -1.0f : 1.0f;
    const Vec3 step = input.dab.averageNormal * (sign * input.dab.radius * kDepth);
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        positions[i] = input.level.positions[input.vertices[i]] + step * input.weights[i];
    }
}

} // namespace cumadh::sculpt
