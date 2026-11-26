#include "bake/target_surface.h"

#include "core/multires/subdivision.h"

#include <cmath>
#include <utility>

namespace cumadh::bake {

bool refineUVsLinearly(const Mesh& coarse, const std::vector<Vec2>& coarseUVs, const Mesh& fine,
                       std::vector<Vec2>& fineUVs) {
    const uint32_t vertexChildren = coarse.vertexCount();
    const uint32_t faceChildrenEnd = vertexChildren + coarse.faceCount();
    if (coarseUVs.size() != coarse.corners.size() || fine.faceCount() != coarse.corners.size()) {
        return false;
    }
    fineUVs.assign(fine.corners.size(), Vec2{});
    for (uint32_t f = 0; f < coarse.faceCount(); ++f) {
        const Face& face = coarse.faces[f];
        const uint32_t n = face.cornerCount;
        Vec2 centre{};
        for (uint32_t j = 0; j < n; ++j) {
            centre = centre + coarseUVs[face.firstCorner + j];
        }
        centre = centre / static_cast<float>(n);
        for (uint32_t j = 0; j < n; ++j) {
            // Child face j of face f grows from corner j (subdivision.h: children of a
            // face are consecutive, one per corner).
            const Face& child = fine.faces[face.firstCorner + j];
            if (child.cornerCount != 4) {
                return false;
            }
            const uint32_t parentVertex = coarse.corners[face.firstCorner + j];
            uint32_t k = 4;
            for (uint32_t i = 0; i < 4; ++i) {
                if (fine.corners[child.firstCorner + i] == parentVertex) {
                    k = i;
                }
            }
            const uint32_t opposite = fine.corners[child.firstCorner + (k + 2) % 4];
            if (k == 4 || opposite != vertexChildren + f ||
                fine.corners[child.firstCorner + (k + 1) % 4] < faceChildrenEnd ||
                fine.corners[child.firstCorner + (k + 3) % 4] < faceChildrenEnd) {
                return false;
            }
            // Winding is kept, so the corner after the vertex child lies on the edge to
            // the next coarse corner, and the one before it on the edge from the previous.
            const Vec2 here = coarseUVs[face.firstCorner + j];
            const Vec2 next = coarseUVs[face.firstCorner + (j + 1) % n];
            const Vec2 previous = coarseUVs[face.firstCorner + (j + n - 1) % n];
            fineUVs[child.firstCorner + k] = here;
            fineUVs[child.firstCorner + (k + 1) % 4] = (here + next) * 0.5f;
            fineUVs[child.firstCorner + (k + 2) % 4] = centre;
            fineUVs[child.firstCorner + (k + 3) % 4] = (previous + here) * 0.5f;
        }
    }
    return true;
}

bool buildTargetSurface(const Mesh& target, uint32_t smoothSteps, bool smoothUVs, TargetSurface& out,
                        std::string& error) {
    if (target.uvs.size() != target.corners.size() || target.corners.empty()) {
        error = "the target mesh has no UVs";
        return false;
    }
    if (!cornersInRange(target)) {
        error = "the target mesh has a face corner out of range";
        return false;
    }
    Mesh current;
    current.positions = target.positions;
    current.faces = target.faces;
    current.corners = target.corners;
    current.uvs = target.uvs;
    for (uint32_t step = 0; step < smoothSteps; ++step) {
        SubdivisionResult refined = subdivide(current, current.positions);
        if (!refined.ok()) {
            error = "the target cannot be subdivided: " + refined.error;
            return false;
        }
        if (!smoothUVs) {
            std::vector<Vec2> linear;
            if (!refineUVsLinearly(current, current.uvs, refined.mesh, linear)) {
                error = "unexpected child layout while refining UVs";
                return false;
            }
            refined.mesh.uvs = std::move(linear);
        }
        current = std::move(refined.mesh);
    }
    out.mesh = std::move(current);
    out.normals = angleWeightedNormals(out.mesh);
    out.triangles = fanTriangles(out.mesh);
    return computeMikkTangents(out.mesh, out.normals, out.triangles, out.tangents, error);
}

TargetSample sampleTarget(const TargetSurface& surface, uint32_t triangle, Vec3 bary) {
    const Mesh& mesh = surface.mesh;
    const std::size_t base = std::size_t{triangle} * 3;
    const uint32_t c[3] = {surface.triangles.corners[base], surface.triangles.corners[base + 1],
                           surface.triangles.corners[base + 2]};
    const float w[3] = {bary.x, bary.y, bary.z};
    TargetSample s;
    s.triangle = triangle;
    s.bary = bary;
    float signSum = 0.0f;
    for (int i = 0; i < 3; ++i) {
        const uint32_t v = mesh.corners[c[i]];
        s.position += mesh.positions[v] * w[i];
        s.frame.normal += surface.normals[v] * w[i];
        s.frame.tangent += surface.tangents.tangents[base + i] * w[i];
        signSum += surface.tangents.signs[base + i] * w[i];
    }
    s.frame.sign = signSum < 0.0f ? -1.0f : 1.0f;

    const Vec3 p0 = mesh.positions[mesh.corners[c[0]]];
    const Vec3 e1 = mesh.positions[mesh.corners[c[1]]] - p0;
    const Vec3 e2 = mesh.positions[mesh.corners[c[2]]] - p0;
    const Vec2 t1 = mesh.uvs[c[1]] - mesh.uvs[c[0]];
    const Vec2 t2 = mesh.uvs[c[2]] - mesh.uvs[c[0]];
    const float det = t1.x * t2.y - t2.x * t1.y;
    if (det != 0.0f) {
        s.dPdu = (e1 * t2.y - e2 * t1.y) / det;
        s.dPdv = (e2 * t1.x - e1 * t2.x) / det;
    }
    return s;
}

} // namespace cumadh::bake
