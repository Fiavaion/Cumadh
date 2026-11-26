#pragma once

// Smoothing a value per vertex over a mesh's edges at the scale of the quads a remesh
// asks for (ADR-024): the frozen region's border (frozen_border.h) and the curvature that
// adaptive density follows (remesh.cpp) are taken at that scale, since a quad mesh cannot
// follow anything finer.

#include "core/mesh/mesh.h"

#include <cstdint>
#include <vector>

namespace cumadh::remesh {

// Each pass replaces every value by the mean of itself and the mean of its edge
// neighbours (a vertex without neighbours keeps its value). Parallel, and the same bits for
// any thread count (each vertex reads only the previous pass).
std::vector<float> smoothVertexValues(const Mesh& mesh, std::vector<float> values, uint32_t passes);

struct QuadScale {
    float side = 0.0f;   // a target quad's side: sqrt(area / targetFaces)
    float edge = 0.0f;   // the mesh's mean edge length
    uint32_t passes = 1; // smoothVertexValues passes reaching about one side (2 (side / edge)^2, 1-400)
};
QuadScale quadScale(const Mesh& mesh, uint32_t targetFaces);

} // namespace cumadh::remesh
