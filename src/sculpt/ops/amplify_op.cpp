#include "sculpt/ops/amplify_op.h"

#include "core/mesh/mesh.h"

namespace cumadh::sculpt {

void AmplifyOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const float gain = (input.dab.invert ? -1.0f : 1.0f) * kGain;
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        const Vec3 p = input.level.positions[input.vertices[i]];
        positions[i] = p + (p - input.neighbourMean[i]) * (gain * input.weights[i]);
    }
}

} // namespace cumadh::sculpt
