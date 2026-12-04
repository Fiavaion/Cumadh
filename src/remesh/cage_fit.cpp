#include "remesh/cage_fit.h"

#include "bake/correspondence.h"
#include "core/math/parallel_for.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/normals.h"
#include "core/multires/subdivision.h"
#include "remesh/closest_point.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <utility>

namespace cumadh::remesh {
namespace {

// One Catmull-Clark step of a mesh, kept so its positions can be re-smoothed each round, and
// the limit stencil read off it (cage_fit.h). After one step every face is a quad, and a
// coarse vertex's limit position is that of its child, the fine level's vertex of the same
// number (subdivision.h).
class LimitStencil {
  public:
    LimitStencil(const Mesh& coarse, std::span<const Vec3> positions) : m_coarse(coarse) {
        SubdivisionResult finer = subdivide(coarse, positions);
        if (!finer.ok()) {
            return;
        }
        m_fine = std::move(finer.mesh);
        m_adjacency = buildAdjacency(m_fine);
        m_ok = true;
    }

    bool ok() const { return m_ok; }

    // The coarse vertices' limit positions and limit normals at `positions`.
    bool evaluate(std::span<const Vec3> positions, std::vector<Vec3>& limits, std::vector<Vec3>& normals) {
        std::string error;
        if (!smoothInto(m_coarse, positions, m_fine.positions, error)) {
            return false;
        }
        const uint32_t count = m_coarse.vertexCount();
        const std::vector<Vec3> fineNormals = computeVertexNormals(m_fine);
        limits.resize(count);
        normals.assign(fineNormals.begin(), fineNormals.begin() + count);
        parallelFor(count, 4096, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                limits[v] = limitOf(static_cast<uint32_t>(v));
            }
        });
        return true;
    }

  private:
    Vec3 limitOf(uint32_t v) const {
        const std::vector<Vec3>& p = m_fine.positions;
        const std::span<const uint32_t> around = m_adjacency.verticesAroundVertex(v);
        const std::span<const uint32_t> faces = m_adjacency.facesAroundVertex(v);
        Vec3 borderSum{};
        uint32_t borderNeighbours = 0;
        bool manifold = true;
        for (const uint32_t u : around) {
            const std::optional<uint32_t> edge = m_adjacency.findEdge(v, u);
            const std::size_t edgeFaces = edge ? m_adjacency.facesAroundEdge(*edge).size() : 0;
            if (edgeFaces == 1) {
                borderSum += p[u];
                ++borderNeighbours;
            } else if (edgeFaces != 2) {
                manifold = false;
            }
        }
        if (!manifold || faces.empty()) {
            return p[v];
        }
        if (borderNeighbours > 0) {
            // On an open border: a corner (one face) stays; else the border curve's limit.
            return borderNeighbours == 2 && faces.size() > 1 ? (borderSum + p[v] * 4.0f) / 6.0f : p[v];
        }
        Vec3 edgeSum{};
        for (const uint32_t u : around) {
            edgeSum += p[u];
        }
        Vec3 diagonalSum{};
        for (const uint32_t f : faces) {
            const std::span<const uint32_t> corners = m_fine.faceVertices(f);
            const auto at = std::find(corners.begin(), corners.end(), v) - corners.begin();
            diagonalSum += p[corners[(static_cast<std::size_t>(at) + 2) % corners.size()]];
        }
        const auto n = static_cast<float>(faces.size());
        return (p[v] * (n * n) + edgeSum * 4.0f + diagonalSum) / (n * (n + 5.0f));
    }

    const Mesh& m_coarse;
    Mesh m_fine;
    Adjacency m_adjacency;
    bool m_ok = false;
};

// A half (with symmetry, the piece on the plane's positive side) and its mirror image, the
// vertices of the cut shared, as mirrorAndWeld (symmetry_cut.h) will weld them: the image of
// half vertex v is vertex image[v], v itself on the cut. The half's vertices keep their numbers.
struct MirroredWhole {
    Mesh mesh;
    std::vector<uint32_t> image;

    MirroredWhole(const Mesh& half, std::span<const uint8_t> onCut) {
        const uint32_t n = half.vertexCount();
        image.resize(n);
        uint32_t next = n;
        for (uint32_t v = 0; v < n; ++v) {
            image[v] = onCut[v] ? v : next++;
        }
        mesh.positions.resize(next);
        for (uint32_t f = 0; f < half.faceCount(); ++f) {
            mesh.addFace(half.faceVertices(f));
        }
        std::vector<uint32_t> reversed;
        for (uint32_t f = 0; f < half.faceCount(); ++f) {
            const std::span<const uint32_t> v = half.faceVertices(f);
            reversed.assign(v.rbegin(), v.rend());
            for (uint32_t& corner : reversed) {
                corner = image[corner];
            }
            mesh.addFace(reversed);
        }
    }

    // The whole's positions for the half's `positions`.
    void place(std::span<const Vec3> positions, const MirrorPlane& plane) {
        std::copy(positions.begin(), positions.end(), mesh.positions.begin());
        for (uint32_t v = 0; v < image.size(); ++v) {
            if (image[v] != v) {
                mesh.positions[image[v]] = plane.reflect(positions[v]);
            }
        }
    }
};

} // namespace

uint32_t undoFolds(Mesh& mesh, const Adjacency& adjacency, std::span<const Vec3> before,
                   const std::optional<MirrorPlane>& seam, std::span<const uint8_t> onSeam) {
    std::vector<Vec3> faceNormals(mesh.faceCount());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        faceNormals[f] = polygonNormalTimesTwoArea(mesh, before, f);
    }
    uint32_t undone = 0;
    const auto undo = [&](uint32_t f) {
        bool any = false;
        for (const uint32_t v : mesh.faceVertices(f)) {
            if (mesh.positions[v] != before[v]) {
                mesh.positions[v] = before[v];
                ++undone;
                any = true;
            }
        }
        return any;
    };
    // A corner of face f that was convex and is not (its two edges turn against the face's
    // normal): Catmull-Clark folds a quad with a reflex corner.
    const auto corner = [&](std::span<const Vec3> p, std::span<const uint32_t> c, std::size_t i,
                            Vec3 normal) {
        const Vec3 at = p[c[i]];
        return dot(cross(p[c[(i + 1) % c.size()]] - at, p[c[(i + c.size() - 1) % c.size()]] - at), normal);
    };
    const auto concave = [&](uint32_t f) {
        const std::span<const uint32_t> c = mesh.faceVertices(f);
        const Vec3 normal = polygonNormalTimesTwoArea(mesh, f);
        for (std::size_t i = 0; i < c.size(); ++i) {
            if (corner(mesh.positions, c, i, normal) < 0.0f && corner(before, c, i, faceNormals[f]) >= 0.0f) {
                return true;
            }
        }
        return false;
    };
    // Face f, on the cut, folded against its own mirror image (`normal` and its image more than
    // 90 degrees apart): the plane's component of the normal is the larger.
    const auto againstImage = [&](Vec3 normal) {
        const float across = seam->axis == 0 ? normal.x : seam->axis == 1 ? normal.y : normal.z;
        return dot(normal, normal) - 2.0f * across * across < 0.0f;
    };
    // Until a pass undoes nothing: an undo only puts vertices back where they were, so each
    // pass that undoes anything leaves fewer moved, and the loop ends. A bounded number of
    // passes could stop with the faces beside the last vertices put back still folded.
    for (bool again = true; again;) {
        again = false;
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            if (dot(polygonNormalTimesTwoArea(mesh, f), faceNormals[f]) < 0.0f || concave(f)) {
                again = undo(f) || again;
            }
        }
        for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
            const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
            if (faces.size() == 2 && dot(faceNormals[faces[0]], faceNormals[faces[1]]) >= 0.0f &&
                dot(polygonNormalTimesTwoArea(mesh, faces[0]), polygonNormalTimesTwoArea(mesh, faces[1])) <
                    0.0f) {
                again = undo(faces[0]) || again;
                again = undo(faces[1]) || again;
            }
            const Edge& edge = adjacency.edges[e];
            if (seam && faces.size() == 1 && onSeam[edge.v0] && onSeam[edge.v1] &&
                !againstImage(faceNormals[faces[0]]) &&
                againstImage(polygonNormalTimesTwoArea(mesh, faces[0]))) {
                again = undo(faces[0]) || again;
            }
        }
    }
    return undone;
}

std::vector<Vec3> limitPositions(const Mesh& mesh, std::span<const Vec3> positions) {
    LimitStencil stencil(mesh, positions);
    std::vector<Vec3> limits;
    std::vector<Vec3> normals;
    if (!stencil.ok() || !stencil.evaluate(positions, limits, normals)) {
        return {};
    }
    return limits;
}

CageFit fitCage(Mesh& base, const Mesh& surface, const CageFitOptions& options) {
    bake::SourceSurface target;
    std::string error;
    if (base.vertexCount() == 0 || base.faceCount() == 0 ||
        !bake::buildSourceSurface(surface, true, target, error)) {
        return {};
    }
    return fitCage(base, target, options);
}

CageFit fitCage(Mesh& base, const bake::SourceSurface& target, const CageFitOptions& options) {
    CageFit fit;
    const uint32_t count = base.vertexCount();
    if (count == 0 || base.faceCount() == 0 || target.mesh == nullptr || !target.bvh) {
        return fit;
    }
    const Mesh& surface = *target.mesh;
    const Adjacency adjacency = buildAdjacency(base);
    // Held vertices, and those on the cut, which move along the plane only.
    std::vector<uint8_t> held(count, 0);
    std::vector<uint8_t> onSeam(count, 0);
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        if (adjacency.facesAroundEdge(e).size() == 2) {
            continue;
        }
        for (const uint32_t v : {adjacency.edges[e].v0, adjacency.edges[e].v1}) {
            if (options.seam &&
                std::fabs(options.seam->signedDistance(base.positions[v])) <= options.seamSnap) {
                onSeam[v] = 1;
            } else {
                held[v] = 1;
            }
        }
    }
    if (options.sharpDegrees > 0.0f) {
        const auto limit = static_cast<float>(std::cos(options.sharpDegrees * 3.14159265358979 / 180.0));
        for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
            const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
            if (faces.size() == 2 && dot(normalize(polygonNormalTimesTwoArea(base, faces[0])),
                                         normalize(polygonNormalTimesTwoArea(base, faces[1]))) < limit) {
                held[adjacency.edges[e].v0] = held[adjacency.edges[e].v1] = 1;
            }
        }
    }
    for (uint32_t v = 0; v < count && v < options.held.size(); ++v) {
        held[v] = held[v] || options.held[v];
    }
    // With a cut: its vertices onto the plane, as the weld will put them, and the limit
    // positions those of the welded whole, so the cut is fitted as the interior it becomes. Its
    // open-border limit, (a + 4 v + b) / 6, is not the whole's, and fitting it left a groove
    // along the plane once welded. The half is fitted, the image follows it: the result stays
    // symmetric. Failing the whole (OpenSubdiv refusing its topology), the half alone.
    std::optional<MirroredWhole> whole;
    if (std::find(onSeam.begin(), onSeam.end(), uint8_t{1}) != onSeam.end()) {
        for (uint32_t v = 0; v < count; ++v) {
            if (onSeam[v]) {
                base.positions[v] = options.seam->project(base.positions[v]);
            }
        }
        whole.emplace(base, onSeam);
        whole->place(base.positions, *options.seam);
    }
    std::optional<LimitStencil> stencil;
    if (options.polygonal) {
        whole.reset(); // the half's own vertices are fitted; its image follows at the weld
    } else if (whole) {
        stencil.emplace(whole->mesh, whole->mesh.positions);
        if (!stencil->ok()) {
            stencil.reset();
            whole.reset();
        }
    }
    if (!stencil && !options.polygonal) {
        stencil.emplace(base, base.positions);
        if (!stencil->ok()) {
            return fit;
        }
    }
    // At most half a vertex's mean edge length per round.
    std::vector<float> reach(count, 0.0f);
    for (uint32_t v = 0; v < count; ++v) {
        const std::span<const uint32_t> around = adjacency.verticesAroundVertex(v);
        float sum = 0.0f;
        for (const uint32_t u : around) {
            sum += length(base.positions[u] - base.positions[v]);
        }
        reach[v] = around.empty() ? 0.0f : 0.5f * sum / static_cast<float>(around.size());
    }

    std::vector<Vec3> limits;
    std::vector<Vec3> normals;
    std::vector<Vec3> step(count);
    std::vector<uint8_t> moved(count, 0);
    // The difference from each limit position to its nearest facing surface point.
    const auto differences = [&]() {
        double largest = 0.0;
        if (options.polygonal) {
            limits = base.positions;
            normals = computeVertexNormals(base);
        } else if (whole) {
            whole->place(base.positions, *options.seam);
        }
        if (!options.polygonal &&
            !stencil->evaluate(whole ? std::span<const Vec3>(whole->mesh.positions) : base.positions, limits,
                               normals)) {
            return -1.0;
        }
        std::vector<float> distance(count, 0.0f);
        parallelFor(count, 1024, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                const Vec3 p = limits[v];
                const SurfaceRegion facing{p, std::numeric_limits<float>::max(), normals[v]};
                ClosestPoint nearest = regionClosest(*target.bvh, surface, p, facing);
                if (!nearest.found) {
                    nearest = closestPoint(*target.bvh, surface, p);
                }
                step[v] = nearest.found ? nearest.point - p : Vec3{};
                distance[v] = length(step[v]);
            }
        });
        for (uint32_t v = 0; v < count; ++v) {
            largest = std::max(largest, static_cast<double>(distance[v]));
        }
        return largest;
    };
    for (uint32_t round = 0; round < kCageFitRounds; ++round) {
        const double largest = differences();
        if (largest < 0.0) {
            return fit;
        }
        if (round == 0) {
            fit.distanceBefore = largest;
        }
        const std::vector<Vec3> before = base.positions;
        for (uint32_t v = 0; v < count; ++v) {
            if (held[v]) {
                continue;
            }
            Vec3 move = step[v] * kCageFitDamping;
            if (onSeam[v]) {
                move = options.seam->project(base.positions[v] + move) - base.positions[v];
            }
            if (const float l = length(move); l > reach[v]) {
                move = move * (reach[v] / l);
            }
            base.positions[v] += move;
        }
        fit.undone += undoFolds(base, adjacency, before, options.seam, onSeam);
        for (uint32_t v = 0; v < count; ++v) {
            moved[v] = moved[v] || base.positions[v] != before[v];
        }
    }
    fit.distanceAfter = std::max(0.0, differences());
    fit.moved = static_cast<uint32_t>(std::count(moved.begin(), moved.end(), uint8_t{1}));
    return fit;
}

} // namespace cumadh::remesh
