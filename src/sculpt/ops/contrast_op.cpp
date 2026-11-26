#include "sculpt/ops/contrast_op.h"

#include "core/mesh/mesh.h"

namespace cumadh::sculpt {

void ContrastOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const Vec3 n = input.dab.planeNormal;
    const float gain = (input.dab.invert ? -1.0f : 1.0f) * kGain;
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        const Vec3 p = input.level.positions[input.vertices[i]];
        const float height = dot(p - input.dab.planeOrigin, n);
        positions[i] = p + n * (height * gain * input.weights[i]);
    }
}

} // namespace cumadh::sculpt
