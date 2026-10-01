#include "sculpt/ops/freeze_op.h"

#include "core/mesh/mesh.h"

namespace cre::sculpt {

void FreezeOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        positions[i] = input.level.positions[input.vertices[i]];
    }
}

} // namespace cre::sculpt
