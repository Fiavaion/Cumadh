#include "bake/uv_raster.h"

#include "bake/target_surface.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>

namespace cre::bake {

std::vector<UdimCoordinates> tilesTouched(const TargetSurface& surface) {
    std::set<int> udims;
    const Mesh& mesh = surface.mesh;
    for (uint32_t t = 0; t < surface.triangles.count(); ++t) {
        Vec2 centre{};
        for (int i = 0; i < 3; ++i) {
            centre = centre + mesh.uvs[surface.triangles.corners[std::size_t{t} * 3 + i]];
        }
        centre = centre / 3.0f;
        const float u = std::floor(centre.x);
        const float v = std::floor(centre.y);
        if (!(u >= 0.0f && u < static_cast<float>(kUdimRowLength) && v >= 0.0f && v < 1000.0f)) {
            continue;
        }
        if (const std::optional<int> udim = udimTile(static_cast<int>(u), static_cast<int>(v))) {
            udims.insert(*udim);
        }
    }
    std::vector<UdimCoordinates> tiles;
    for (const int udim : udims) {
        tiles.push_back(*udimCoordinates(udim));
    }
    return tiles;
}

namespace {

// Barycentric weights of (px, py) in the triangle; false for a degenerate triangle.
bool barycentric(const double x[3], const double y[3], double px, double py, double w[3]) {
    const double d = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (d == 0.0) {
        return false;
    }
    w[1] = ((px - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (py - y[0])) / d;
    w[2] = ((x[1] - x[0]) * (py - y[0]) - (px - x[0]) * (y[1] - y[0])) / d;
    w[0] = 1.0 - w[1] - w[2];
    return true;
}

// Whether the triangle and the unit square at (sx, sy) overlap with positive area
// (separating axis test: the box axes and the three edge normals).
bool overlapsSquare(const double x[3], const double y[3], double sx, double sy) {
    const double minX = std::min({x[0], x[1], x[2]});
    const double maxX = std::max({x[0], x[1], x[2]});
    const double minY = std::min({y[0], y[1], y[2]});
    const double maxY = std::max({y[0], y[1], y[2]});
    if (maxX <= sx || minX >= sx + 1.0 || maxY <= sy || minY >= sy + 1.0) {
        return false;
    }
    const double cornersX[4] = {sx, sx + 1.0, sx, sx + 1.0};
    const double cornersY[4] = {sy, sy, sy + 1.0, sy + 1.0};
    for (int e = 0; e < 3; ++e) {
        const int a = e;
        const int b = (e + 1) % 3;
        const double nx = -(y[b] - y[a]);
        const double ny = x[b] - x[a];
        double triMin = 0.0;
        double triMax = 0.0;
        for (int i = 0; i < 3; ++i) {
            const double t = nx * x[i] + ny * y[i];
            triMin = i == 0 ? t : std::min(triMin, t);
            triMax = i == 0 ? t : std::max(triMax, t);
        }
        double boxMin = 0.0;
        double boxMax = 0.0;
        for (int i = 0; i < 4; ++i) {
            const double t = nx * cornersX[i] + ny * cornersY[i];
            boxMin = i == 0 ? t : std::min(boxMin, t);
            boxMax = i == 0 ? t : std::max(boxMax, t);
        }
        if (triMax <= boxMin || boxMax <= triMin) {
            return false;
        }
    }
    return true;
}

// The point of the triangle nearest (px, py), as barycentric weights.
void nearestPoint(const double x[3], const double y[3], double px, double py, double w[3]) {
    if (barycentric(x, y, px, py, w) && w[0] >= 0.0 && w[1] >= 0.0 && w[2] >= 0.0) {
        return;
    }
    double best = -1.0;
    double result[3] = {1.0, 0.0, 0.0};
    for (int e = 0; e < 3; ++e) {
        const int a = e;
        const int b = (e + 1) % 3;
        const double dx = x[b] - x[a];
        const double dy = y[b] - y[a];
        const double lengthSquared = dx * dx + dy * dy;
        double t = lengthSquared > 0.0 ? ((px - x[a]) * dx + (py - y[a]) * dy) / lengthSquared : 0.0;
        t = std::clamp(t, 0.0, 1.0);
        const double qx = x[a] + t * dx - px;
        const double qy = y[a] + t * dy - py;
        const double distance = qx * qx + qy * qy;
        if (best < 0.0 || distance < best) {
            best = distance;
            result[0] = result[1] = result[2] = 0.0;
            result[a] = 1.0 - t;
            result[b] = t;
        }
    }
    w[0] = result[0];
    w[1] = result[1];
    w[2] = result[2];
}

} // namespace

TileRaster::TileRaster(const TargetSurface& surface, UdimCoordinates tile, uint32_t width, uint32_t height)
    : m_width(width), m_height(height), m_cellsX((width + kCell - 1) / kCell),
      m_cellsY((height + kCell - 1) / kCell) {
    const Mesh& mesh = surface.mesh;
    const double tu = tile.u;
    const double tv = tile.v;
    for (uint32_t t = 0; t < surface.triangles.count(); ++t) {
        Triangle tri{t, {}, {}};
        for (int i = 0; i < 3; ++i) {
            const Vec2 uv = mesh.uvs[surface.triangles.corners[std::size_t{t} * 3 + i]];
            tri.x[i] = (double(uv.x) - tu) * width;
            tri.y[i] = (tv + 1.0 - double(uv.y)) * height;
        }
        const double minX = std::min({tri.x[0], tri.x[1], tri.x[2]});
        const double maxX = std::max({tri.x[0], tri.x[1], tri.x[2]});
        const double minY = std::min({tri.y[0], tri.y[1], tri.y[2]});
        const double maxY = std::max({tri.y[0], tri.y[1], tri.y[2]});
        if (maxX <= 0.0 || minX >= width || maxY <= 0.0 || minY >= height) {
            continue;
        }
        m_triangles.push_back(tri);
    }

    // Bin into cells, in two passes (count, then fill), keeping triangle order per cell.
    const auto cellRange = [this](const Triangle& tri, uint32_t& x0, uint32_t& x1, uint32_t& y0,
                                  uint32_t& y1) {
        const auto cellOf = [](double value, uint32_t cells) {
            const double c = std::floor(value / kCell);
            return static_cast<uint32_t>(std::clamp(c, 0.0, double(cells - 1)));
        };
        x0 = cellOf(std::min({tri.x[0], tri.x[1], tri.x[2]}), m_cellsX);
        x1 = cellOf(std::max({tri.x[0], tri.x[1], tri.x[2]}), m_cellsX);
        y0 = cellOf(std::min({tri.y[0], tri.y[1], tri.y[2]}), m_cellsY);
        y1 = cellOf(std::max({tri.y[0], tri.y[1], tri.y[2]}), m_cellsY);
    };
    m_cellStarts.assign(std::size_t{m_cellsX} * m_cellsY + 1, 0);
    for (const Triangle& tri : m_triangles) {
        uint32_t x0 = 0, x1 = 0, y0 = 0, y1 = 0;
        cellRange(tri, x0, x1, y0, y1);
        for (uint32_t cy = y0; cy <= y1; ++cy) {
            for (uint32_t cx = x0; cx <= x1; ++cx) {
                ++m_cellStarts[std::size_t{cy} * m_cellsX + cx + 1];
            }
        }
    }
    for (std::size_t i = 1; i < m_cellStarts.size(); ++i) {
        m_cellStarts[i] += m_cellStarts[i - 1];
    }
    m_cellItems.resize(m_cellStarts.back());
    std::vector<uint32_t> fill(m_cellStarts.begin(), m_cellStarts.end() - 1);
    for (uint32_t i = 0; i < m_triangles.size(); ++i) {
        uint32_t x0 = 0, x1 = 0, y0 = 0, y1 = 0;
        cellRange(m_triangles[i], x0, x1, y0, y1);
        for (uint32_t cy = y0; cy <= y1; ++cy) {
            for (uint32_t cx = x0; cx <= x1; ++cx) {
                m_cellItems[fill[std::size_t{cy} * m_cellsX + cx]++] = i;
            }
        }
    }
}

const TileRaster::Triangle* TileRaster::containing(double x, double y, uint32_t cell, Vec3& bary) const {
    for (uint32_t i = m_cellStarts[cell]; i < m_cellStarts[cell + 1]; ++i) {
        const Triangle& tri = m_triangles[m_cellItems[i]];
        double w[3];
        if (barycentric(tri.x, tri.y, x, y, w) && w[0] >= 0.0 && w[1] >= 0.0 && w[2] >= 0.0) {
            bary = {float(w[0]), float(w[1]), float(w[2])};
            return &tri;
        }
    }
    return nullptr;
}

bool TileRaster::texelSamples(uint32_t x, uint32_t y, uint32_t supersampling,
                              std::vector<TexelSample>& out) const {
    const uint32_t cell = (y / kCell) * m_cellsX + x / kCell;
    const uint32_t n = std::max(supersampling, 1u);
    bool any = false;
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const double px = x + (i + 0.5) / n;
            const double py = y + (j + 0.5) / n;
            Vec3 bary;
            if (const Triangle* tri = containing(px, py, cell, bary)) {
                out.push_back({tri->index, bary});
                any = true;
            }
        }
    }
    if (any) {
        return true;
    }
    for (uint32_t i = m_cellStarts[cell]; i < m_cellStarts[cell + 1]; ++i) {
        const Triangle& tri = m_triangles[m_cellItems[i]];
        if (!overlapsSquare(tri.x, tri.y, x, y)) {
            continue;
        }
        double w[3];
        nearestPoint(tri.x, tri.y, x + 0.5, y + 0.5, w);
        out.push_back({tri.index, {float(w[0]), float(w[1]), float(w[2])}});
        return true;
    }
    return false;
}

} // namespace cre::bake
