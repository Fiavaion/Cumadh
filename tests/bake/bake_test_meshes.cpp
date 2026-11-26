#include "bake_test_meshes.h"

#include "core/mesh/primitives.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace cumadh::bake::testing {

Mesh uvPlane(uint32_t n, float size, float uOffset, float vOffset) {
    Mesh mesh;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            mesh.positions.push_back({size * float(i) / float(n), size * float(j) / float(n), 0.0f});
        }
    }
    const auto at = [n](uint32_t i, uint32_t j) { return j * (n + 1) + i; };
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t corners[4] = {at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)};
            mesh.addFace({corners[0], corners[1], corners[2], corners[3]});
            for (const uint32_t v : corners) {
                const Vec3 p = mesh.positions[v];
                mesh.uvs.push_back({p.x / size + uOffset, p.y / size + vOffset});
            }
        }
    }
    return mesh;
}

Mesh uvQuadSphere(uint32_t n) {
    Mesh mesh = makeQuadSphere(n);
    // Per cube side (+X, -X, +Y, -Y, +Z, -Z): two axes across it with t1 x t2 = outward.
    const Vec3 axes[6][3] = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
                             {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}}, {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
                             {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}, {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}}};
    mesh.uvs.clear();
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        Vec3 centre{};
        for (const uint32_t i : v) {
            centre += mesh.positions[i];
        }
        int side = 0;
        float best = -1.0f;
        for (int s = 0; s < 6; ++s) {
            const float along = dot(centre, axes[s][0]);
            if (along > best) {
                best = along;
                side = s;
            }
        }
        const float column = float(side % 3);
        const float row = float(side / 3);
        for (const uint32_t i : v) {
            const Vec3 p = mesh.positions[i];
            const Vec3 q = p / dot(p, axes[side][0]); // onto the cube side's plane
            const float a = dot(q, axes[side][1]);
            const float b = dot(q, axes[side][2]);
            mesh.uvs.push_back({(column + 0.05f + 0.9f * (a + 1.0f) * 0.5f) / 3.0f,
                                (row + 0.05f + 0.9f * (b + 1.0f) * 0.5f) / 2.0f});
        }
    }
    return mesh;
}

MultiresMesh vdmAsset(uint32_t levels) {
    MultiresMesh mesh(uvQuadSphere(3));
    for (uint32_t l = 0; l < levels; ++l) {
        mesh.addLevel();
    }
    const MultiresLevel& top = mesh.levelData(levels);
    std::vector<uint32_t> vertices(top.smoothed.size());
    std::vector<Vec3> positions(top.smoothed.size());
    const Vec3 across{0.3f, 1.0f, 0.2f};
    for (uint32_t v = 0; v < vertices.size(); ++v) {
        const Vec3 p = top.smoothed[v];
        const Vec3 n = top.frames[v].normal;
        const float h =
            0.06f * std::sin(5.0f * p.x + 1.0f) * std::cos(4.0f * p.y) + 0.03f * std::sin(7.0f * p.z);
        const Vec3 sideways = cross(n, across) * (0.04f * std::sin(3.0f * p.z + 2.0f * p.x));
        vertices[v] = v;
        positions[v] = p + n * h + sideways;
    }
    mesh.setPositions(levels, vertices, positions);
    return mesh;
}

Vec3 sampleBilinear(const BakedTile& image, Vec2 uv) {
    const float x = (uv.x - float(image.tile.u)) * float(image.width()) - 0.5f;
    const float y = (float(image.tile.v) + 1.0f - uv.y) * float(image.height()) - 0.5f;
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const float tx = x - fx;
    const float ty = y - fy;
    const auto texel = [&image](float px, float py) {
        const uint32_t ix = uint32_t(std::clamp(px, 0.0f, float(image.width() - 1)));
        const uint32_t iy = uint32_t(std::clamp(py, 0.0f, float(image.height() - 1)));
        const float* t = image.texel(ix, iy);
        return Vec3{t[0], t[1], t[2]};
    };
    const Vec3 top = texel(fx, fy) * (1.0f - tx) + texel(fx + 1.0f, fy) * tx;
    const Vec3 bottom = texel(fx, fy + 1.0f) * (1.0f - tx) + texel(fx + 1.0f, fy + 1.0f) * tx;
    return top * (1.0f - ty) + bottom * ty;
}

} // namespace cumadh::bake::testing
