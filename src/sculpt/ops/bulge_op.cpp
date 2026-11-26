#include "sculpt/ops/bulge_op.h"

#include "core/mesh/mesh.h"

namespace cumadh::sculpt {

void BulgeOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const float rise = (input.dab.invert ? -1.0f : 1.0f) * input.dab.radius * kRate;
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        positions[i] =
            input.level.positions[input.vertices[i]] + input.vertexNormal[i] * (rise * input.weights[i]);
    }
}

} // namespace cumadh::sculpt
