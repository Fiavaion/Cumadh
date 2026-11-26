#include "uv/uv_metrics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace cumadh::uv {
namespace {

struct Point {
    double x = 0.0;
    double y = 0.0;
};

Point point(Vec2 v) { return {v.x, v.y}; }

double cross2(Point o, Point a, Point b) { return (a.x - o.x) * (b.y - o.y) - (b.x - o.x) * (a.y - o.y); }

struct UvTriangle {
    std::array<Point, 3> p;
    uint32_t face = 0;
    double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
};

// Every face's fan triangles in UV space, with their bounds.
std::vector<UvTriangle> uvTriangles(const Mesh& mesh) {
    std::vector<UvTriangle> triangles;
    if (mesh.uvs.size() != mesh.corners.size()) {
        return triangles;
    }
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const Face& face = mesh.faces[f];
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            UvTriangle t;
            t.p = {point(mesh.uvs[face.firstCorner]), point(mesh.uvs[face.firstCorner + i]),
                   point(mesh.uvs[face.firstCorner + i + 1])};
            t.face = f;
            t.minX = std::min({t.p[0].x, t.p[1].x, t.p[2].x});
            t.maxX = std::max({t.p[0].x, t.p[1].x, t.p[2].x});
            t.minY = std::min({t.p[0].y, t.p[1].y, t.p[2].y});
            t.maxY = std::max({t.p[0].y, t.p[1].y, t.p[2].y});
            triangles.push_back(t);
        }
    }
    return triangles;
}

// A uniform grid over UV space: the triangles whose bounds (grown by `grow`) touch a cell.
class Grid {
  public:
    Grid(const std::vector<UvTriangle>& triangles, const std::vector<uint32_t>& members, double cell,
         double grow)
        : m_cell(cell) {
        for (const uint32_t t : members) {
            const UvTriangle& tri = triangles[t];
            for (int64_t y = key(tri.minY - grow); y <= key(tri.maxY + grow); ++y) {
                for (int64_t x = key(tri.minX - grow); x <= key(tri.maxX + grow); ++x) {
                    m_cells[pack(x, y)].push_back(t);
                }
            }
        }
    }
    template <typename Visit>
    void pairs(Visit&& visit) const {
        for (const auto& [cell, members] : m_cells) {
            for (std::size_t i = 0; i < members.size(); ++i) {
                for (std::size_t j = i + 1; j < members.size(); ++j) {
                    visit(cell, members[i], members[j]);
                }
            }
        }
    }
    int64_t key(double v) const { return static_cast<int64_t>(std::floor(v / m_cell)); }
    static uint64_t pack(int64_t x, int64_t y) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y);
    }

  private:
    double m_cell;
    std::unordered_map<uint64_t, std::vector<uint32_t>> m_cells;
};

std::array<Point, 3> shrunk(const std::array<Point, 3>& p) {
    constexpr double kKeep = 1.0 - 1e-5;
    const Point c{(p[0].x + p[1].x + p[2].x) / 3.0, (p[0].y + p[1].y + p[2].y) / 3.0};
    std::array<Point, 3> out;
    for (int i = 0; i < 3; ++i) {
        out[i] = {c.x + (p[i].x - c.x) * kKeep, c.y + (p[i].y - c.y) * kKeep};
    }
    return out;
}

// Whether some edge normal of `a` or `b` separates them.
bool separated(const std::array<Point, 3>& a, const std::array<Point, 3>& b) {
    for (const auto* tri : {&a, &b}) {
        for (int i = 0; i < 3; ++i) {
            const Point e0 = (*tri)[i];
            const Point e1 = (*tri)[(i + 1) % 3];
            const Point n{e0.y - e1.y, e1.x - e0.x};
            double minA = 1e300, maxA = -1e300, minB = 1e300, maxB = -1e300;
            for (int k = 0; k < 3; ++k) {
                const double pa = n.x * a[k].x + n.y * a[k].y;
                const double pb = n.x * b[k].x + n.y * b[k].y;
                minA = std::min(minA, pa);
                maxA = std::max(maxA, pa);
                minB = std::min(minB, pb);
                maxB = std::max(maxB, pb);
            }
            if (maxA < minB || maxB < minA) {
                return true;
            }
        }
    }
    return false;
}

double pointSegment(Point p, Point a, Point b) {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double length2 = dx * dx + dy * dy;
    double t = length2 > 0.0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / length2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    const double ex = a.x + t * dx - p.x;
    const double ey = a.y + t * dy - p.y;
    return std::sqrt(ex * ex + ey * ey);
}

double triangleDistance(const UvTriangle& a, const UvTriangle& b) {
    if (!separated(a.p, b.p)) {
        return 0.0;
    }
    double best = 1e300;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            best = std::min(best, pointSegment(a.p[i], b.p[j], b.p[(j + 1) % 3]));
            best = std::min(best, pointSegment(b.p[i], a.p[j], a.p[(j + 1) % 3]));
        }
    }
    return best;
}

int64_t tileOf(const UvTriangle& t) {
    const double cx = (t.p[0].x + t.p[1].x + t.p[2].x) / 3.0;
    const double cy = (t.p[0].y + t.p[1].y + t.p[2].y) / 3.0;
    return Grid::pack(static_cast<int64_t>(std::floor(cx)), static_cast<int64_t>(std::floor(cy)));
}

uint32_t cornerOf(const Mesh& mesh, uint32_t face, uint32_t vertex) {
    const Face& f = mesh.faces[face];
    for (uint32_t c = 0; c < f.cornerCount; ++c) {
        if (mesh.corners[f.firstCorner + c] == vertex) {
            return f.firstCorner + c;
        }
    }
    return 0xffffffffu;
}

// Whether the edge (a, b) has the same UVs on faces f and g.
bool sameUvs(const Mesh& mesh, uint32_t f, uint32_t g, uint32_t a, uint32_t b) {
    const uint32_t fa = cornerOf(mesh, f, a), fb = cornerOf(mesh, f, b);
    const uint32_t ga = cornerOf(mesh, g, a), gb = cornerOf(mesh, g, b);
    if (fa == 0xffffffffu || fb == 0xffffffffu || ga == 0xffffffffu || gb == 0xffffffffu) {
        return false;
    }
    return mesh.uvs[fa] == mesh.uvs[ga] && mesh.uvs[fb] == mesh.uvs[gb];
}

uint32_t findRoot(std::vector<uint32_t>& parent, uint32_t x) {
    while (parent[x] != x) {
        parent[x] = parent[parent[x]];
        x = parent[x];
    }
    return x;
}

} // namespace

OverlapReport findOverlaps(const Mesh& mesh) {
    OverlapReport report;
    const std::vector<UvTriangle> triangles = uvTriangles(mesh);
    report.triangles = triangles.size();
    std::vector<uint32_t> members;
    double size = 0.0;
    for (uint32_t t = 0; t < triangles.size(); ++t) {
        const UvTriangle& tri = triangles[t];
        if (std::abs(cross2(tri.p[0], tri.p[1], tri.p[2])) < 1e-14) {
            ++report.degenerate;
            continue;
        }
        const double tu = std::floor((tri.p[0].x + tri.p[1].x + tri.p[2].x) / 3.0);
        const double tv = std::floor((tri.p[0].y + tri.p[1].y + tri.p[2].y) / 3.0);
        constexpr double kSlack = 1e-6;
        if (tri.minX < tu - kSlack || tri.maxX > tu + 1.0 + kSlack || tri.minY < tv - kSlack ||
            tri.maxY > tv + 1.0 + kSlack) {
            ++report.crossingTiles;
        }
        members.push_back(t);
        size += (tri.maxX - tri.minX) + (tri.maxY - tri.minY);
    }
    if (members.size() < 2) {
        return report;
    }
    const double cellSize = std::max(1e-6, 2.0 * size / static_cast<double>(members.size()));
    const Grid grid(triangles, members, cellSize, 0.0);
    grid.pairs([&](uint64_t cell, uint32_t i, uint32_t j) {
        const UvTriangle& a = triangles[i];
        const UvTriangle& b = triangles[j];
        if (a.maxX < b.minX || b.maxX < a.minX || a.maxY < b.minY || b.maxY < a.minY ||
            tileOf(a) != tileOf(b)) {
            return;
        }
        // Count each pair once: in the cell holding the low corner of their bounds' overlap.
        if (Grid::pack(grid.key(std::max(a.minX, b.minX)), grid.key(std::max(a.minY, b.minY))) != cell) {
            return;
        }
        if (!separated(shrunk(a.p), shrunk(b.p))) {
            ++report.overlappingPairs;
        }
    });
    return report;
}

Stretch measureStretch(std::span<const Vec3> positions, std::span<const Vec2> uvs) {
    Stretch result;
    double area3d = 0.0;
    double areaUv = 0.0;
    double weighted = 0.0;
    double worst = 0.0;
    std::vector<std::pair<double, double>> largest; // per triangle: largest stretch, surface area
    for (std::size_t t = 0; t + 2 < positions.size() && t + 2 < uvs.size(); t += 3) {
        const Vec3 q1 = positions[t], q2 = positions[t + 1], q3 = positions[t + 2];
        const double s1 = uvs[t].x, s2 = uvs[t + 1].x, s3 = uvs[t + 2].x;
        const double t1 = uvs[t].y, t2 = uvs[t + 1].y, t3 = uvs[t + 2].y;
        const double a3 = 0.5 * length(cross(q2 - q1, q3 - q1));
        const double a = 0.5 * ((s2 - s1) * (t3 - t1) - (s3 - s1) * (t2 - t1));
        if (!(a3 > 0.0)) {
            continue;
        }
        if (std::abs(a) < 1e-14) {
            ++result.degenerate;
            continue;
        }
        // The surface's derivatives along s and along t (double precision throughout).
        const auto axis = [&](double w1, double w2, double w3) {
            return std::array<double, 3>{(q1.x * w1 + q2.x * w2 + q3.x * w3) / (2.0 * a),
                                         (q1.y * w1 + q2.y * w2 + q3.y * w3) / (2.0 * a),
                                         (q1.z * w1 + q2.z * w2 + q3.z * w3) / (2.0 * a)};
        };
        const auto dot3 = [](const std::array<double, 3>& u, const std::array<double, 3>& v) {
            return u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
        };
        const std::array<double, 3> ss = axis(t2 - t3, t3 - t1, t1 - t2);
        const std::array<double, 3> st = axis(s3 - s2, s1 - s3, s2 - s1);
        const double aa = dot3(ss, ss), bb = dot3(ss, st), cc = dot3(st, st);
        const double l2 = (aa + cc) / 2.0;
        const double gamma = std::sqrt(((aa + cc) + std::sqrt((aa - cc) * (aa - cc) + 4.0 * bb * bb)) / 2.0);
        area3d += a3;
        areaUv += std::abs(a);
        weighted += l2 * a3;
        worst = std::max(worst, gamma);
        largest.emplace_back(gamma, a3);
    }
    if (area3d > 0.0 && areaUv > 0.0) {
        const double scale = std::sqrt(areaUv / area3d);
        result.l2 = std::sqrt(weighted / area3d) * scale;
        result.linf = worst * scale;
        std::sort(largest.begin(), largest.end());
        double covered = 0.0;
        for (const auto& [gamma, a3] : largest) {
            covered += a3;
            result.p99 = gamma * scale;
            if (covered >= 0.99 * area3d) {
                break;
            }
        }
    }
    return result;
}

Stretch measureStretch(const Mesh& mesh) {
    std::vector<Vec3> positions;
    std::vector<Vec2> uvs;
    if (mesh.uvs.size() != mesh.corners.size()) {
        return {};
    }
    for (const Face& face : mesh.faces) {
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            for (const uint32_t c : {face.firstCorner, face.firstCorner + i, face.firstCorner + i + 1}) {
                positions.push_back(mesh.positions[mesh.corners[c]]);
                uvs.push_back(mesh.uvs[c]);
            }
        }
    }
    return measureStretch(positions, uvs);
}

std::vector<uint32_t> uvCharts(const Mesh& mesh, const Adjacency& adjacency, uint32_t* count) {
    std::vector<uint32_t> parent(mesh.faceCount());
    std::iota(parent.begin(), parent.end(), 0u);
    if (mesh.uvs.size() == mesh.corners.size()) {
        for (uint32_t v = 0; v < adjacency.vertexFaces.rowCount(); ++v) {
            // The faces around v, joined where their corners at v have the same UV.
            const std::span<const uint32_t> faces = adjacency.facesAroundVertex(v);
            for (std::size_t i = 0; i < faces.size(); ++i) {
                const uint32_t ci = cornerOf(mesh, faces[i], v);
                for (std::size_t j = 0; j < i; ++j) {
                    const uint32_t cj = cornerOf(mesh, faces[j], v);
                    if (ci != 0xffffffffu && cj != 0xffffffffu && mesh.uvs[ci] == mesh.uvs[cj]) {
                        parent[findRoot(parent, faces[i])] = findRoot(parent, faces[j]);
                    }
                }
            }
        }
    }
    std::vector<uint32_t> chart(mesh.faceCount());
    std::unordered_map<uint32_t, uint32_t> number;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const uint32_t root = findRoot(parent, f);
        const auto [it, added] = number.emplace(root, static_cast<uint32_t>(number.size()));
        chart[f] = it->second;
    }
    if (count != nullptr) {
        *count = static_cast<uint32_t>(number.size());
    }
    return chart;
}

double minChartGap(const Mesh& mesh, std::span<const uint32_t> faceChart, int resolution, double cutoff) {
    const std::vector<UvTriangle> triangles = uvTriangles(mesh);
    std::vector<uint32_t> members(triangles.size());
    std::iota(members.begin(), members.end(), 0u);
    const double reach = cutoff / resolution;
    const Grid grid(triangles, members, std::max(reach, 1e-6), reach * 0.5);
    double best = cutoff;
    std::unordered_set<uint64_t> seen;
    grid.pairs([&](uint64_t, uint32_t i, uint32_t j) {
        const UvTriangle& a = triangles[i];
        const UvTriangle& b = triangles[j];
        if (faceChart[a.face] == faceChart[b.face] || tileOf(a) != tileOf(b)) {
            return;
        }
        if (!seen.insert((uint64_t{std::min(i, j)} << 32) | std::max(i, j)).second) {
            return;
        }
        best = std::min(best, triangleDistance(a, b) * resolution);
    });
    return best;
}

std::vector<Edge> uvSeamEdges(const Mesh& mesh, const Adjacency& adjacency) {
    std::vector<Edge> seams;
    if (mesh.uvs.size() != mesh.corners.size()) {
        return seams;
    }
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
        if (faces.size() == 2 &&
            !sameUvs(mesh, faces[0], faces[1], adjacency.edges[e].v0, adjacency.edges[e].v1)) {
            seams.push_back(adjacency.edges[e]);
        }
    }
    return seams;
}

double mirrorError(const Mesh& mesh, const MirrorHalves& halves) {
    double worst = 0.0;
    for (uint32_t f = 0; f < mesh.faceCount() && f < halves.source.size(); ++f) {
        const uint32_t source = halves.source[f];
        if (source == MirrorHalves::kUnwrapped) {
            continue;
        }
        const Face& to = mesh.faces[f];
        const Face& from = mesh.faces[source];
        const uint32_t n = to.cornerCount;
        for (uint32_t j = 0; j < n; ++j) {
            const Vec2 uv = mesh.uvs[from.firstCorner + j];
            const double mirrored = 2.0 * std::floor(uv.x) + 1.0 - uv.x;
            const Vec2 got = mesh.uvs[to.firstCorner + (halves.cornerKey[f] + n - j) % n];
            worst =
                std::max({worst, std::abs(got.x - mirrored), std::abs(static_cast<double>(got.y) - uv.y)});
        }
    }
    return worst;
}

} // namespace cumadh::uv
