#include "vdm_reference.h"

#include "bake/vector_displacement.h"
#include "bake_test_meshes.h"
#include "core/math/bounds.h"

#include <algorithm>
#include <cmath>

namespace cumadh::bake::testing {

std::vector<Vec3> displaceLikeCycles(const TargetSurface& surface, const BakedTile& vdm, float scale) {
    const Mesh& mesh = surface.mesh;
    std::vector<Vec3> displaced = mesh.positions;
    std::vector<bool> done(mesh.vertexCount(), false);
    for (uint32_t t = 0; t < surface.triangles.count(); ++t) {
        for (uint32_t i = 0; i < 3; ++i) {
            const std::size_t triangleCorner = std::size_t{t} * 3 + i;
            const uint32_t corner = surface.triangles.corners[triangleCorner];
            const uint32_t v = mesh.corners[corner];
            if (done[v]) {
                continue;
            }
            done[v] = true;
            const InterpolatedFrame frame{surface.normals[v], surface.tangents.tangents[triangleCorner],
                                          surface.tangents.signs[triangleCorner]};
            const Vec3 value = sampleBilinear(vdm, mesh.uvs[corner]) * scale;
            displaced[v] = mesh.positions[v] + decodeCyclesTangent(value, frame);
        }
    }
    return displaced;
}

VdmError compareVertices(std::span<const Vec3> displaced, std::span<const Vec3> reference) {
    VdmError error;
    double sumSquares = 0.0;
    for (std::size_t v = 0; v < reference.size(); ++v) {
        const double d = length(displaced[v] - reference[v]);
        error.maxDistance = std::max(error.maxDistance, d);
        sumSquares += d * d;
    }
    error.rmsDistance = reference.empty() ? 0.0 : std::sqrt(sumSquares / double(reference.size()));
    error.diagonal = length(boundsOf(reference).size());
    return error;
}

} // namespace cumadh::bake::testing
