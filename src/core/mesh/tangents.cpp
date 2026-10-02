#include "core/mesh/tangents.h"

#include "core/mesh/mesh.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace cre {
namespace {

// Corners of one vertex share a tangent when they share the UV (bit for bit) and the
// handedness: such corners are one vertex of the UV layout, on one side of a mirror.
struct CornerKey {
    uint32_t vertex = 0;
    uint32_t u = 0;
    uint32_t v = 0;
    bool mirrored = false;

    friend bool operator==(const CornerKey&, const CornerKey&) = default;
};

struct CornerKeyHash {
    std::size_t operator()(const CornerKey& key) const {
        uint64_t h = key.vertex;
        h = h * 0x9E3779B97F4A7C15ull ^ key.u;
        h = h * 0x9E3779B97F4A7C15ull ^ key.v;
        h = h * 0x9E3779B97F4A7C15ull ^ (key.mirrored ? 1u : 0u);
        return static_cast<std::size_t>(h ^ (h >> 29));
    }
};

// Twice the signed area of the face's UV polygon (shoelace): negative where the UVs are
// mirrored against the face's winding.
float uvArea(const Mesh& mesh, const Face& face) {
    float area = 0.0f;
    for (uint32_t i = 0; i < face.cornerCount; ++i) {
        const Vec2 a = mesh.uvs[face.firstCorner + i];
        const Vec2 b = mesh.uvs[face.firstCorner + (i + 1) % face.cornerCount];
        area += a.x * b.y - b.x * a.y;
    }
    return area;
}

float angleBetween(Vec3 a, Vec3 b) {
    const float la = length(a);
    const float lb = length(b);
    if (la <= 0.0f || lb <= 0.0f) {
        return 0.0f;
    }
    return std::acos(std::clamp(dot(a, b) / (la * lb), -1.0f, 1.0f));
}

// A unit vector orthogonal to `n` (for corners whose UVs give no direction).
Vec3 anyPerpendicular(Vec3 n) {
    const Vec3 axis = std::abs(n.x) < 0.9f ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 1.0f, 0.0f};
    const Vec3 t = normalize(axis - n * dot(n, axis));
    return length(t) > 0.0f ? t : Vec3{1.0f, 0.0f, 0.0f};
}

std::mutex g_generatorMutex;
std::shared_ptr<const TangentGenerator> g_generator;

} // namespace

std::vector<Vec4> BasicTangentGenerator::cornerTangents(const Mesh& mesh,
                                                        std::span<const Vec3> normals) const {
    if (mesh.uvs.size() != mesh.corners.size() || mesh.uvs.empty() ||
        normals.size() != mesh.positions.size()) {
        return {};
    }
    // Each corner's group: its vertex's first key (group = vertex), or another (a group
    // past the vertices, from the map).
    const uint32_t vertexCount = mesh.vertexCount();
    std::vector<CornerKey> primary(vertexCount);
    std::vector<uint8_t> hasPrimary(vertexCount, 0);
    std::unordered_map<CornerKey, uint32_t, CornerKeyHash> extraGroups;
    std::vector<uint32_t> cornerGroup(mesh.corners.size(), 0);
    std::vector<uint8_t> faceMirrored(mesh.faces.size(), 0);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const Face& face = mesh.faces[f];
        faceMirrored[f] = uvArea(mesh, face) < 0.0f ? 1 : 0;
        for (uint32_t i = 0; i < face.cornerCount; ++i) {
            const uint32_t corner = face.firstCorner + i;
            const uint32_t vertex = mesh.corners[corner];
            const Vec2 uv = mesh.uvs[corner];
            const CornerKey key{vertex, std::bit_cast<uint32_t>(uv.x), std::bit_cast<uint32_t>(uv.y),
                                faceMirrored[f] != 0};
            if (hasPrimary[vertex] == 0) {
                hasPrimary[vertex] = 1;
                primary[vertex] = key;
            }
            if (key == primary[vertex]) {
                cornerGroup[corner] = vertex;
            } else {
                const auto [it, added] =
                    extraGroups.try_emplace(key, vertexCount + static_cast<uint32_t>(extraGroups.size()));
                cornerGroup[corner] = it->second;
            }
        }
    }

    // Per fan triangle: the tangent of the UV gradient, onto each corner's normal plane,
    // weighted by the corner's angle, summed per group.
    std::vector<Vec3> sums(vertexCount + extraGroups.size());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const Face& face = mesh.faces[f];
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            const uint32_t corners[3] = {face.firstCorner, face.firstCorner + i, face.firstCorner + i + 1};
            const Vec3 p0 = mesh.positions[mesh.corners[corners[0]]];
            const Vec3 e1 = mesh.positions[mesh.corners[corners[1]]] - p0;
            const Vec3 e2 = mesh.positions[mesh.corners[corners[2]]] - p0;
            const Vec2 t0 = mesh.uvs[corners[0]];
            const Vec2 d1 = mesh.uvs[corners[1]] - t0;
            const Vec2 d2 = mesh.uvs[corners[2]] - t0;
            const float det = d1.x * d2.y - d2.x * d1.y;
            if (det == 0.0f || !std::isfinite(det)) {
                continue; // no UV gradient here
            }
            const Vec3 tangent = normalize((e1 * d2.y - e2 * d1.y) * (det > 0.0f ? 1.0f : -1.0f));
            for (int k = 0; k < 3; ++k) {
                const uint32_t corner = corners[k];
                const Vec3 p = mesh.positions[mesh.corners[corner]];
                const Vec3 a = mesh.positions[mesh.corners[corners[(k + 1) % 3]]] - p;
                const Vec3 b = mesh.positions[mesh.corners[corners[(k + 2) % 3]]] - p;
                const Vec3 n = normals[mesh.corners[corner]];
                const Vec3 projected = normalize(tangent - n * dot(n, tangent));
                sums[cornerGroup[corner]] += projected * angleBetween(a, b);
            }
        }
    }

    std::vector<Vec4> result(mesh.corners.size());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const Face& face = mesh.faces[f];
        const float handedness = faceMirrored[f] != 0 ? -1.0f : 1.0f;
        for (uint32_t i = 0; i < face.cornerCount; ++i) {
            const uint32_t corner = face.firstCorner + i;
            const Vec3 n = normals[mesh.corners[corner]];
            // A sum of vectors in the normal's plane (all of a group share the vertex).
            Vec3 t = normalize(sums[cornerGroup[corner]]);
            if (length(t) == 0.0f) {
                t = anyPerpendicular(n);
            }
            result[corner] = {t.x, t.y, t.z, handedness};
        }
    }
    return result;
}

std::shared_ptr<const TangentGenerator> tangentGenerator() {
    const std::lock_guard lock(g_generatorMutex);
    if (!g_generator) {
        g_generator = std::make_shared<BasicTangentGenerator>();
    }
    return g_generator;
}

void setTangentGenerator(std::shared_ptr<const TangentGenerator> generator) {
    const std::lock_guard lock(g_generatorMutex);
    g_generator = std::move(generator);
}

} // namespace cre
