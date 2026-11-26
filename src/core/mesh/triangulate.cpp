#include "core/mesh/triangulate.h"

#include "core/mesh/mesh.h"

namespace cumadh {

uint64_t triangleCount(const Mesh& mesh) {
    uint64_t count = 0;
    for (const Face& face : mesh.faces) {
        if (face.cornerCount >= 3) {
            count += face.cornerCount - 2;
        }
    }
    return count;
}

std::vector<uint32_t> triangulateFaces(const Mesh& mesh) {
    std::vector<uint32_t> indices;
    indices.reserve(static_cast<std::size_t>(triangleCount(mesh)) * 3);
    for (uint32_t face = 0; face < mesh.faceCount(); ++face) {
        const std::span<const uint32_t> verts = mesh.faceVertices(face);
        for (std::size_t i = 1; i + 1 < verts.size(); ++i) {
            indices.push_back(verts[0]);
            indices.push_back(verts[i]);
            indices.push_back(verts[i + 1]);
        }
    }
    return indices;
}

} // namespace cumadh
