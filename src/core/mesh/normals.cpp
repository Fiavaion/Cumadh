#include "core/mesh/normals.h"

#include "core/mesh/mesh.h"

#include <algorithm>
#include <cmath>

namespace cumadh {

Vec3 polygonNormalTimesTwoArea(const Mesh& mesh, uint32_t face) {
    return polygonNormalTimesTwoArea(mesh, mesh.positions, face);
}

Vec3 polygonNormalTimesTwoArea(const Mesh& mesh, std::span<const Vec3> positions, uint32_t face) {
    // Newell's method: sum, over every edge (a -> b), the cross product a x b. For a
    // planar polygon this is exactly twice its area times its unit normal. Positions
    // are taken relative to the first vertex, which gives the same sum but avoids
    // cancellation error when the mesh sits far from the origin.
    const std::span<const uint32_t> verts = mesh.faceVertices(face);
    if (verts.size() < 3) {
        return Vec3{};
    }
    const Vec3 origin = positions[verts[0]];
    Vec3 sum;
    for (std::size_t i = 1; i + 1 < verts.size(); ++i) {
        const Vec3 a = positions[verts[i]] - origin;
        const Vec3 b = positions[verts[i + 1]] - origin;
        sum += cross(a, b);
    }
    return sum;
}

std::vector<Vec3> computeVertexNormals(const Mesh& mesh) {
    return computeVertexNormals(mesh, mesh.positions);
}

float cornerAngle(const Mesh& mesh, std::span<const Vec3> positions, uint32_t face, std::size_t corner) {
    const std::span<const uint32_t> v = mesh.faceVertices(face);
    const std::size_t n = v.size();
    const Vec3 p = positions[v[corner]];
    const Vec3 toPrevious = normalize(positions[v[(corner + n - 1) % n]] - p);
    const Vec3 toNext = normalize(positions[v[(corner + 1) % n]] - p);
    return std::acos(std::clamp(dot(toPrevious, toNext), -1.0f, 1.0f));
}

std::vector<Vec3> computeVertexNormals(const Mesh& mesh, std::span<const Vec3> positions) {
    std::vector<Vec3> normals(positions.size());
    for (uint32_t face = 0; face < mesh.faceCount(); ++face) {
        const Vec3 unit = normalize(polygonNormalTimesTwoArea(mesh, positions, face));
        const std::span<const uint32_t> vertices = mesh.faceVertices(face);
        for (std::size_t corner = 0; corner < vertices.size(); ++corner) {
            normals[vertices[corner]] += unit * cornerAngle(mesh, positions, face, corner);
        }
    }
    for (Vec3& n : normals) {
        n = normalize(n);
    }
    return normals;
}

} // namespace cumadh
