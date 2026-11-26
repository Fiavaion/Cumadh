#include "sculpt/ops/foamy_op.h"

#include "core/mesh/mesh.h"

#include <cmath>

namespace cumadh::sculpt {

void FoamyOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const float rise = (input.dab.invert ? -1.0f : 1.0f) * input.dab.radius * kRate;
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        const Vec3 p = input.level.positions[input.vertices[i]];
        const float w = input.weights[i];
        const float relax = std::fmin(1.0f, kRelax * w);
        positions[i] = p + (input.neighbourMean[i] - p) * relax + input.vertexNormal[i] * (rise * w);
    }
}

} // namespace cumadh::sculpt
