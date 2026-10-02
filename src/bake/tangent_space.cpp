#include "bake/tangent_space.h"

#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"

#include <mikktspace.h>

#include <algorithm>
#include <cmath>

namespace cre::bake {

std::vector<Vec3> angleWeightedNormals(const Mesh& mesh) {
    return angleWeightedNormals(mesh, mesh.positions);
}

std::vector<Vec3> angleWeightedNormals(const Mesh& mesh, std::span<const Vec3> positions) {
    std::vector<Vec3> sums(positions.size());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        const Vec3 faceNormal = normalize(polygonNormalTimesTwoArea(mesh, positions, f));
        const std::size_t n = v.size();
        for (std::size_t i = 0; i < n; ++i) {
            const Vec3 p = positions[v[i]];
            const Vec3 toPrevious = normalize(positions[v[(i + n - 1) % n]] - p);
            const Vec3 toNext = normalize(positions[v[(i + 1) % n]] - p);
            const float angle = std::acos(std::clamp(dot(toPrevious, toNext), -1.0f, 1.0f));
            sums[v[i]] += faceNormal * angle;
        }
    }
    for (Vec3& n : sums) {
        const float len = length(n);
        n = len > 0.0f ? n / len : Vec3{0, 0, 1};
    }
    return sums;
}

FanTriangles fanTriangles(const Mesh& mesh) {
    FanTriangles out;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const Face& face = mesh.faces[f];
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            out.corners.push_back(face.firstCorner);
            out.corners.push_back(face.firstCorner + i);
            out.corners.push_back(face.firstCorner + i + 1);
            out.faces.push_back(f);
        }
    }
    return out;
}

namespace {

struct MikkInput {
    const Mesh* mesh;
    std::span<const Vec3> normals;
    const FanTriangles* triangles;
    CornerTangents* out;
};

const MikkInput& input(const SMikkTSpaceContext* context) {
    return *static_cast<const MikkInput*>(context->m_pUserData);
}

uint32_t meshCorner(const SMikkTSpaceContext* context, int face, int vertex) {
    return input(context).triangles->corners[std::size_t(face) * 3 + std::size_t(vertex)];
}

int faceCount(const SMikkTSpaceContext* context) {
    return static_cast<int>(input(context).triangles->count());
}

int verticesOfFace(const SMikkTSpaceContext*, const int) { return 3; }

void position(const SMikkTSpaceContext* context, float out[], const int face, const int vertex) {
    const Vec3 p =
        input(context).mesh->positions[input(context).mesh->corners[meshCorner(context, face, vertex)]];
    out[0] = p.x;
    out[1] = p.y;
    out[2] = p.z;
}

void normal(const SMikkTSpaceContext* context, float out[], const int face, const int vertex) {
    const Vec3 n = input(context).normals[input(context).mesh->corners[meshCorner(context, face, vertex)]];
    out[0] = n.x;
    out[1] = n.y;
    out[2] = n.z;
}

void texCoord(const SMikkTSpaceContext* context, float out[], const int face, const int vertex) {
    const Vec2 uv = input(context).mesh->uvs[meshCorner(context, face, vertex)];
    out[0] = uv.x;
    out[1] = uv.y;
}

void setTangent(const SMikkTSpaceContext* context, const float tangent[], const float sign, const int face,
                const int vertex) {
    const std::size_t index = std::size_t(face) * 3 + std::size_t(vertex);
    CornerTangents& out = *input(context).out;
    out.tangents[index] = {tangent[0], tangent[1], tangent[2]};
    out.signs[index] = sign < 0.0f ? -1.0f : 1.0f;
}

} // namespace

bool computeMikkTangents(const Mesh& mesh, std::span<const Vec3> vertexNormals, const FanTriangles& triangles,
                         CornerTangents& out, std::string& error) {
    if (mesh.uvs.size() != mesh.corners.size()) {
        error = "the target mesh has no UVs";
        return false;
    }
    out.tangents.assign(std::size_t{triangles.count()} * 3, Vec3{1, 0, 0});
    out.signs.assign(std::size_t{triangles.count()} * 3, 1.0f);
    MikkInput data{&mesh, vertexNormals, &triangles, &out};
    SMikkTSpaceInterface callbacks{};
    callbacks.m_getNumFaces = faceCount;
    callbacks.m_getNumVerticesOfFace = verticesOfFace;
    callbacks.m_getPosition = position;
    callbacks.m_getNormal = normal;
    callbacks.m_getTexCoord = texCoord;
    callbacks.m_setTSpaceBasic = setTangent;
    SMikkTSpaceContext context{};
    context.m_pInterface = &callbacks;
    context.m_pUserData = &data;
    if (genTangSpaceDefault(&context) == 0) {
        error = "MikkTSpace failed (out of memory)";
        return false;
    }
    return true;
}

Vec3 decodeTangentNormal(const InterpolatedFrame& frame, Vec3 t) {
    return normalize(frame.tangent * t.x + frame.bitangent() * t.y + frame.normal * t.z);
}

Vec3 encodeTangentNormal(const InterpolatedFrame& frame, Vec3 n) {
    const Vec3 vT = frame.tangent;
    const Vec3 vB = frame.bitangent();
    const Vec3 vN = frame.normal;
    const Vec3 row0 = cross(vB, vN);
    const Vec3 row1 = cross(vN, vT);
    const Vec3 row2 = cross(vT, vB);
    const float s = dot(vT, row0) < 0.0f ? -1.0f : 1.0f;
    return normalize(Vec3{dot(n, row0), dot(n, row1), dot(n, row2)} * s);
}

Vec3 normalToColour(Vec3 n, GreenChannel green) {
    const float g = green == GreenChannel::OpenGL ? n.y : -n.y;
    return {n.x * 0.5f + 0.5f, g * 0.5f + 0.5f, n.z * 0.5f + 0.5f};
}

} // namespace cre::bake
