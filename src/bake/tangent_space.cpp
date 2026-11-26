#include "bake/tangent_space.h"

#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"

#include <mikktspace.h>

#include <algorithm>
#include <cmath>

namespace cumadh::bake {

std::vector<Vec3> angleWeightedNormals(const Mesh& mesh) {
    return angleWeightedNormals(mesh, mesh.positions);
}

std::vector<Vec3> angleWeightedNormals(const Mesh& mesh, std::span<const Vec3> positions) {
    std::vector<Vec3> normals = computeVertexNormals(mesh, positions);
    for (Vec3& n : normals) {
        if (n == Vec3{}) {
            n = Vec3{0, 0, 1}; // a vertex with no face area: any unit normal will do
        }
    }
    return normals;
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

std::vector<Vec4> MikkTangentGenerator::cornerTangents(const Mesh& mesh,
                                                       std::span<const Vec3> normals) const {
    if (mesh.uvs.empty() || mesh.uvs.size() != mesh.corners.size()) {
        return {};
    }
    const FanTriangles triangles = fanTriangles(mesh);
    CornerTangents frames;
    std::string error;
    if (!computeMikkTangents(mesh, normals, triangles, frames, error)) {
        return {}; // out of memory: no tangents, so normal maps show unperturbed
    }
    std::vector<Vec4> result(mesh.corners.size(), Vec4{1.0f, 0.0f, 0.0f, 1.0f});
    std::vector<uint8_t> taken(mesh.corners.size(), 0);
    for (std::size_t i = 0; i < triangles.corners.size(); ++i) {
        const uint32_t corner = triangles.corners[i];
        if (taken[corner] == 0) {
            const Vec3 t = frames.tangents[i];
            result[corner] = Vec4{t.x, t.y, t.z, frames.signs[i]};
            taken[corner] = 1;
        }
    }
    return result;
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

} // namespace cumadh::bake
