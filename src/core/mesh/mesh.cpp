#include "core/mesh/mesh.h"

namespace cumadh {

void Mesh::addFace(std::span<const uint32_t> vertices) {
    faces.push_back(Face{static_cast<uint32_t>(corners.size()), static_cast<uint32_t>(vertices.size())});
    corners.insert(corners.end(), vertices.begin(), vertices.end());
}

} // namespace cumadh
