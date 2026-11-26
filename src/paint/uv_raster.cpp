#include "paint/uv_raster.h"

#include "core/mesh/mesh.h"
#include "paint/tiled_texture.h"

#include <algorithm>
#include <cmath>

namespace cumadh::paint {
namespace {

float edge(Vec2 a, Vec2 b, Vec2 p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); }

int floorToInt(float v) { return static_cast<int>(std::floor(v)); }

} // namespace

int udimOf(Vec2 uv) {
    if (!(uv.x >= 0.0f) || !(uv.y >= 0.0f) || !(uv.x < 10.0f) || !(uv.y < 900.0f)) {
        return 0;
    }
    return udimTile(floorToInt(uv.x), floorToInt(uv.y)).value_or(0);
}

Vec2 toTexelSpace(Vec2 uv, int udim, int side) {
    const UdimCoordinates square = udimCoordinates(udim).value_or(UdimCoordinates{});
    const auto s = static_cast<float>(side);
    return {(uv.x - static_cast<float>(square.u)) * s, (static_cast<float>(square.v + 1) - uv.y) * s};
}

Vec2 toUv(Vec2 t, int udim, int side) {
    const UdimCoordinates square = udimCoordinates(udim).value_or(UdimCoordinates{});
    const auto s = static_cast<float>(side);
    return {static_cast<float>(square.u) + t.x / s, static_cast<float>(square.v + 1) - t.y / s};
}

float signedArea2(const Vec2 t[3]) { return edge(t[0], t[1], t[2]); }

bool faceTriangleTexels(const Mesh& mesh, uint32_t face, uint32_t fanIndex, int side, int& udim, Vec2 t[3]) {
    const Face& f = mesh.faces[face];
    const uint32_t c0 = f.firstCorner;
    const Vec2 uv[3] = {mesh.uvs[c0], mesh.uvs[c0 + fanIndex + 1], mesh.uvs[c0 + fanIndex + 2]};
    const Vec2 centroid = (uv[0] + uv[1] + uv[2]) / 3.0f;
    udim = udimOf(centroid);
    if (udim == 0) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        t[i] = toTexelSpace(uv[i], udim, side);
    }
    return signedArea2(t) != 0.0f;
}

void appendFaceTriangles(const Mesh& mesh, uint32_t face, int side, std::vector<UvTriangle>& out) {
    const Face& f = mesh.faces[face];
    if (f.cornerCount < 3) {
        return;
    }
    for (uint32_t i = 0; i + 2 < f.cornerCount; ++i) {
        UvTriangle tri;
        if (!faceTriangleTexels(mesh, face, i, side, tri.udim, tri.t)) {
            continue;
        }
        tri.face = face;
        tri.area = signedArea2(tri.t);
        tri.p[0] = mesh.positions[mesh.corners[f.firstCorner]];
        tri.p[1] = mesh.positions[mesh.corners[f.firstCorner + i + 1]];
        tri.p[2] = mesh.positions[mesh.corners[f.firstCorner + i + 2]];
        tri.normal = normalize(cross(tri.p[1] - tri.p[0], tri.p[2] - tri.p[0]));
        out.push_back(tri);
    }
}

TexelRect texelBounds(const Vec2 t[3], int padding, int side) {
    const float minX = std::min({t[0].x, t[1].x, t[2].x});
    const float maxX = std::max({t[0].x, t[1].x, t[2].x});
    const float minY = std::min({t[0].y, t[1].y, t[2].y});
    const float maxY = std::max({t[0].y, t[1].y, t[2].y});
    // Texel x's centre x + 0.5 lies within `padding` of [minX, maxX] for
    // minX - padding - 0.5 <= x <= maxX + padding - 0.5.
    const auto pad = static_cast<float>(padding);
    TexelRect r;
    r.x0 = std::max(0, static_cast<int>(std::ceil(minX - pad - 0.5f)));
    r.y0 = std::max(0, static_cast<int>(std::ceil(minY - pad - 0.5f)));
    r.x1 = std::min(side, static_cast<int>(std::floor(maxX + pad - 0.5f)) + 1);
    r.y1 = std::min(side, static_cast<int>(std::floor(maxY + pad - 0.5f)) + 1);
    return r;
}

bool texelInside(const Vec2 t[3], float area, int x, int y, Barycentric& weights) {
    const Vec2 p{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f};
    const float e0 = edge(t[1], t[2], p);
    const float e1 = edge(t[2], t[0], p);
    const float e2 = edge(t[0], t[1], p);
    const bool inside =
        area > 0.0f ? (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f) : (e0 <= 0.0f && e1 <= 0.0f && e2 <= 0.0f);
    if (!inside) {
        return false;
    }
    weights = {e0 / area, e1 / area, e2 / area};
    return true;
}

float nearestOnTriangle(const Vec2 t[3], int x, int y, Barycentric& w) {
    // Ericson, Real-Time Collision Detection 5.1.5, in the plane.
    const Vec2 p{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f};
    const Vec2 a = t[0];
    const Vec2 b = t[1];
    const Vec2 c = t[2];
    const Vec2 ab = b - a;
    const Vec2 ac = c - a;
    const Vec2 ap = p - a;
    const float d1 = dot(ab, ap);
    const float d2 = dot(ac, ap);
    const auto result = [&](float wa, float wb, float wc) {
        w = {wa, wb, wc};
        const Vec2 q = a * wa + b * wb + c * wc;
        return dot(p - q, p - q);
    };
    if (d1 <= 0.0f && d2 <= 0.0f) {
        return result(1.0f, 0.0f, 0.0f);
    }
    const Vec2 bp = p - b;
    const float d3 = dot(ab, bp);
    const float d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) {
        return result(0.0f, 1.0f, 0.0f);
    }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float v = d1 / (d1 - d3);
        return result(1.0f - v, v, 0.0f);
    }
    const Vec2 cp = p - c;
    const float d5 = dot(ab, cp);
    const float d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) {
        return result(0.0f, 0.0f, 1.0f);
    }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float v = d2 / (d2 - d6);
        return result(1.0f - v, 0.0f, v);
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float v = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return result(0.0f, 1.0f - v, v);
    }
    const float denominator = 1.0f / (va + vb + vc);
    const float v = vb * denominator;
    const float u = vc * denominator;
    return result(1.0f - v - u, v, u);
}

} // namespace cumadh::paint
