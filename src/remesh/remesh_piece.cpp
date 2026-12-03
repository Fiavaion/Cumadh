#include "remesh/remesh_piece.h"

#include "bake/correspondence.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/normals.h"
#include "remesh/cage_fit.h"
#include "remesh/closest_point.h"
#include "remesh/decimate.h"
#include "remesh/frozen_border.h"
#include "remesh/guide_field.h"
#include "remesh/remesh_density.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cumadh::remesh {
namespace {

// Guide curves (RemeshOptions::guideCurves, ADR-026, amended by the remesh rework's R5):
// resampled to a quarter of a quad and smoothed (smoothGuideCurves), then orientation
// constraints (FieldConstraints::guides) pulling the finest levels' field along them, firmest
// within half a quad of a curve and easing out at two quads; and, with guideDensity
// above 1, that much more density wanted along the curves, eased from the curve out to two
// quads (adaptive density, which this turns on). With symmetry only one half is remeshed: a
// curve on the other half is mirrored onto it.
void applyGuides(const Mesh& tri, const RemeshOptions& options, uint32_t targetFaces,
                 QuadRemeshInput& input) {
    const auto side = static_cast<float>(std::sqrt(surfaceArea(tri) / static_cast<double>(targetFaces)));
    std::vector<std::vector<Vec3>> curves = smoothGuideCurves(options.guideCurves, 0.25f * side);
    if (options.symmetry) {
        for (std::size_t c = 0, count = curves.size(); c < count; ++c) {
            std::vector<Vec3> mirrored = curves[c];
            for (Vec3& p : mirrored) {
                p = options.symmetry->reflect(p);
            }
            curves.push_back(std::move(mirrored));
        }
    }
    input.constraints.guideBand = 0.5f * side;
    input.constraints.guideReach = 2.0f * side;
    const float density = std::clamp(options.guideDensity, 1.0f, RemeshOptions::kMaxGuideDensity);
    if (density > 1.0f) {
        const GuideField field(curves, input.constraints.guideReach);
        if (input.density.size() != tri.vertexCount()) {
            input.density.assign(tri.vertexCount(), 1.0f);
        }
        for (uint32_t v = 0; v < tri.vertexCount(); ++v) {
            const GuideField::Nearest closest = field.nearest(tri.positions[v]);
            if (closest.found) {
                const float w = guideWeight(closest.distance, 0.0f, input.constraints.guideReach);
                input.density[v] *= 1.0f + (density - 1.0f) * w;
            }
        }
        input.adaptive = true;
    }
    input.constraints.guides = std::move(curves);
}

// Untangling (fix request C-002): on a narrow, sharply curved part (the test head's nose)
// QuadriFlow can leave a knot of tiny quads folded over each other, faces meeting at more
// than 90 degrees along an edge, which a remesh that rounds sharp edges should never leave.
// With preserveSharpEdges a box's kept edges are 90 degrees, so there only faces nearly back
// to back, at more than 150, count as folded. Each round finds those edges, takes the
// vertices of their faces and kUntangleRings rings around them, relaxes them by
// kUntanglePasses passes (each vertex to its edge neighbours' mean), then puts them back onto
// `surface` (the triangles QuadriFlow solved on), until no fold is left or kUntangleRounds
// have run. Snapping only after the passes matters: snapped every pass, a knot on a narrow
// ridge collapses into slivers instead of opening. A pleat (a strip of quads folded under
// its neighbours, as at 19 000 target quads on the test head) opens only a little each
// round, hence the many passes and rounds; the knots are small, so they cost little. Border
// vertices stay (with symmetry the cut, which must stay on the plane). Returns the vertices
// moved, counted once each, and the folded edges left.
constexpr float kFoldedCosine = 0.0f;         // cos 90 degrees
constexpr float kFoldedCosineSharp = -0.866f; // cos 150 degrees
constexpr int kUntangleRounds = 20;
constexpr int kUntangleRings = 2;
constexpr int kUntanglePasses = 32;

struct Untangled {
    uint64_t moved = 0;
    uint64_t folded = 0; // folded edges left where the surface does not fold as much
};

Untangled untangleFolds(Mesh& mesh, const Mesh& surface, float foldedCosine) {
    if (mesh.faceCount() == 0) {
        return {};
    }
    const Adjacency adjacency = buildAdjacency(mesh);
    std::vector<char> border(mesh.vertexCount(), 0);
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        if (adjacency.facesAroundEdge(e).size() != 2) {
            border[adjacency.edges[e].v0] = border[adjacency.edges[e].v1] = 1;
        }
    }
    bake::SourceSurface target;
    std::string error;
    if (!bake::buildSourceSurface(surface, true, target, error)) {
        return {};
    }
    std::vector<char> moved(mesh.vertexCount(), 0);
    std::vector<Vec3> normals(mesh.faceCount());
    const auto faceNormal = [&](uint32_t f) { return normalize(polygonNormalTimesTwoArea(mesh, f)); };
    // The normal of `surface` nearest face f's centre: where it turns as sharply as the
    // faces do (a thin wall's rim, a tooth's edge), the faces follow the surface, not a knot.
    const auto sourceNormal = [&](uint32_t f) {
        Vec3 centre{};
        const std::span<const uint32_t> corners = mesh.faceVertices(f);
        for (const uint32_t v : corners) {
            centre += mesh.positions[v];
        }
        const ClosestPoint nearest =
            closestPoint(*target.bvh, surface, centre / static_cast<float>(corners.size()));
        if (!nearest.found) {
            return faceNormal(f);
        }
        const Vec3 a = surface.positions[nearest.triangle[0]];
        return normalize(
            cross(surface.positions[nearest.triangle[1]] - a, surface.positions[nearest.triangle[2]] - a));
    };
    const auto foldedEdge = [&](uint32_t e) {
        const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
        return faces.size() == 2 && dot(normals[faces[0]], normals[faces[1]]) < foldedCosine &&
               dot(sourceNormal(faces[0]), sourceNormal(faces[1])) >= foldedCosine;
    };
    for (int round = 0; round < kUntangleRounds; ++round) {
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            normals[f] = faceNormal(f);
        }
        std::vector<char> knot(mesh.vertexCount(), 0);
        bool folded = false;
        for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
            if (foldedEdge(e)) {
                folded = true;
                for (const uint32_t f : adjacency.facesAroundEdge(e)) {
                    for (const uint32_t v : mesh.faceVertices(f)) {
                        knot[v] = 1;
                    }
                }
            }
        }
        if (!folded) {
            break;
        }
        for (int ring = 0; ring < kUntangleRings; ++ring) {
            std::vector<char> grown = knot;
            for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
                if (knot[v]) {
                    for (const uint32_t n : adjacency.verticesAroundVertex(v)) {
                        grown[n] = 1;
                    }
                }
            }
            knot = std::move(grown);
        }
        // How tangled the knot's region is: its folded edges and its faces turned against the
        // surface. A round is kept only if it leaves the region less tangled: relaxed and
        // snapped, a small piece (a tooth of a few hundred quads, nearly all of it inside the
        // rings) or a thin wall can crumple instead of opening (the Skull starter's teeth).
        std::vector<uint32_t> region;
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            const std::span<const uint32_t> corners = mesh.faceVertices(f);
            if (std::any_of(corners.begin(), corners.end(), [&](uint32_t v) { return knot[v] != 0; })) {
                region.push_back(f);
            }
        }
        const auto tangle = [&] {
            uint64_t count = 0;
            for (const uint32_t f : region) {
                normals[f] = faceNormal(f);
            }
            for (const uint32_t f : region) {
                count += dot(normals[f], sourceNormal(f)) < 0.0f ? 1 : 0;
                const std::span<const uint32_t> corners = mesh.faceVertices(f);
                for (std::size_t k = 0; k < corners.size(); ++k) {
                    const uint32_t a = corners[k];
                    const uint32_t b = corners[(k + 1) % corners.size()];
                    const std::optional<uint32_t> e = adjacency.findEdge(a, b);
                    // Each edge once: from its first face.
                    if (e && adjacency.facesAroundEdge(*e).front() == f && foldedEdge(*e)) {
                        ++count;
                    }
                }
            }
            return count;
        };
        const uint64_t before = tangle();
        const std::vector<Vec3> kept = mesh.positions;
        for (int pass = 0; pass < kUntanglePasses; ++pass) {
            std::vector<Vec3> next = mesh.positions;
            for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
                const std::span<const uint32_t> around = adjacency.verticesAroundVertex(v);
                if (!knot[v] || border[v] || around.empty()) {
                    continue;
                }
                Vec3 mean{};
                for (const uint32_t n : around) {
                    mean += mesh.positions[n];
                }
                next[v] = mean / static_cast<float>(around.size());
            }
            mesh.positions = std::move(next);
        }
        for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
            if (knot[v] && !border[v]) {
                const ClosestPoint onSurface = closestPoint(*target.bvh, surface, mesh.positions[v]);
                if (onSurface.found) {
                    mesh.positions[v] = onSurface.point;
                }
            }
        }
        if (tangle() >= before) {
            mesh.positions = kept; // no better: the same knot would only do the same again
            break;
        }
        for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
            if (knot[v] && !border[v]) {
                moved[v] = 1;
            }
        }
    }
    Untangled result;
    result.moved = static_cast<uint64_t>(std::count(moved.begin(), moved.end(), char{1}));
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        normals[f] = faceNormal(f);
    }
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        result.folded += foldedEdge(e) ? 1 : 0;
    }
    return result;
}

// QuadriFlow runs on a piece with other seeds while it leaves folds (remeshPiece), when the
// piece is asked for at least kSeedRetryQuads and is not already being remeshed finer: a piece
// that comes out short (a tooth, or the Skull's cranium with guides) is remeshed finer instead
// (remesh.cpp), and seeds on top of that took the Skull with guides from 52 to 250 s.
constexpr uint32_t kSeedAttempts = 3;
constexpr uint32_t kSeedRetryQuads = 1000;

// The largest distance of a face centre of `base` from `surface`'s triangles.
float farthestFaceCentre(const Mesh& base, const bake::SourceSurface& surface) {
    float farthest = 0.0f;
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        Vec3 centre{};
        const std::span<const uint32_t> corners = base.faceVertices(f);
        for (const uint32_t v : corners) {
            centre += base.positions[v];
        }
        const ClosestPoint nearest =
            closestPoint(*surface.bvh, *surface.mesh, centre / static_cast<float>(corners.size()));
        if (nearest.found) {
            farthest = std::max(farthest, nearest.distance);
        }
    }
    return farthest;
}

// A base vertex within this many quad sides of a frozen-border feature edge is on the loop
// QuadriFlow made along it, which the cage fit holds.
constexpr float kHeldOnLoop = 0.1f;

// With preserve sharp edges, a base edge whose faces turn more than this is one QuadriFlow
// kept (its sharp-edge test, remesh_options.h), which the cage fit holds.
constexpr float kSharpDegrees = 60.0f;

// Per vertex of `base`, whether it lies within `reach` of one of `edges` (of `tri`): a grid of
// cells as wide as the longest edge or `reach`, each edge entered in the cells its box meets.
std::vector<uint8_t> onFeatureEdges(const Mesh& base, const Mesh& tri, std::span<const Edge> edges,
                                    float reach) {
    std::vector<uint8_t> on(base.vertexCount(), 0);
    if (edges.empty() || !(reach > 0.0f)) {
        return on;
    }
    float cell = reach;
    for (const Edge& e : edges) {
        cell = std::max(cell, length(tri.positions[e.v1] - tri.positions[e.v0]));
    }
    const auto cellOf = [cell](float x) { return static_cast<int64_t>(std::floor(x / cell)); };
    const auto key = [](int64_t x, int64_t y, int64_t z) {
        return (static_cast<uint64_t>(x & 0x1fffff) << 42) | (static_cast<uint64_t>(y & 0x1fffff) << 21) |
               static_cast<uint64_t>(z & 0x1fffff);
    };
    std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
    for (uint32_t i = 0; i < edges.size(); ++i) {
        const Vec3 a = tri.positions[edges[i].v0];
        const Vec3 b = tri.positions[edges[i].v1];
        for (int64_t x = cellOf(std::min(a.x, b.x)); x <= cellOf(std::max(a.x, b.x)); ++x) {
            for (int64_t y = cellOf(std::min(a.y, b.y)); y <= cellOf(std::max(a.y, b.y)); ++y) {
                for (int64_t z = cellOf(std::min(a.z, b.z)); z <= cellOf(std::max(a.z, b.z)); ++z) {
                    grid[key(x, y, z)].push_back(i);
                }
            }
        }
    }
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        const Vec3 p = base.positions[v];
        for (int64_t dx = -1; dx <= 1 && !on[v]; ++dx) {
            for (int64_t dy = -1; dy <= 1 && !on[v]; ++dy) {
                for (int64_t dz = -1; dz <= 1 && !on[v]; ++dz) {
                    const auto it = grid.find(key(cellOf(p.x) + dx, cellOf(p.y) + dy, cellOf(p.z) + dz));
                    if (it == grid.end()) {
                        continue;
                    }
                    for (const uint32_t i : it->second) {
                        const Vec3 a = tri.positions[edges[i].v0];
                        const Vec3 ab = tri.positions[edges[i].v1] - a;
                        const float squared = dot(ab, ab);
                        const float t =
                            squared > 0.0f ? std::clamp(dot(p - a, ab) / squared, 0.0f, 1.0f) : 0.0f;
                        if (length(p - (a + ab * t)) <= reach) {
                            on[v] = 1;
                            break;
                        }
                    }
                }
            }
        }
    }
    return on;
}

} // namespace

// `mesh`'s polygons as fan triangles, with its positions and freeze mask.
Mesh triangulated(const Mesh& mesh) {
    Mesh tri;
    tri.positions = mesh.positions;
    tri.freeze = mesh.freeze;
    tri.faces.reserve(mesh.corners.size());
    tri.corners.reserve(3 * mesh.corners.size());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t k = 1; k + 1 < v.size(); ++k) {
            tri.addFace({v[0], v[k], v[k + 1]});
        }
    }
    return tri;
}

double surfaceArea(const Mesh& mesh) {
    double area = 0.0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        area += 0.5 * static_cast<double>(length(polygonNormalTimesTwoArea(mesh, f)));
    }
    return area;
}

// A control reporting into [from, to] of the caller's.
RemeshControl part(const RemeshControl& control, double from, double to) {
    RemeshControl sub;
    sub.cancel = control.cancel;
    if (control.progress) {
        sub.progress = [&control, from, to](double f) { control.report(from + (to - from) * f); };
    }
    return sub;
}

PieceRemesh remeshPiece(const Mesh& piece, uint32_t targetFaces, const RemeshOptions& options,
                        RemeshReport& report, const RemeshControl& control, bool seedRetries) {
    using Clock = std::chrono::steady_clock;
    PieceRemesh out;
    // Pre-coarsening (ADR-024 amendment): QuadriFlow's time grows with the mesh it solves
    // on, which it never makes coarser than about 10 triangles per target quad (it splits
    // longer edges), so a 2 M-triangle scan to 20 k quads is first decimated to 10 per quad.
    // Any source denser than that is (amended 2026-12-03, rework R2): QuadriFlow's base is
    // better on the decimated copy than on the dense source itself, whose triangles are
    // uniform where the decimation's follow the curvature (the Head starter at 3 levels,
    // 422 k triangles to 20 k quads: the cage's largest distance 1.74 to 1.23 % of the
    // diagonal; the top level's source-to-new distance 1.49 to 0.82 %, the Skull's 2.33 to
    // 1.83 %, with the rework's reprojection and cage fit). Not on every starter: on the decimated Rabbit
    // QuadriFlow left a knot at a paw that the untangling did not open (folded edges 4 to 126; since
    // rework R4, adaptive density and the seed retries below). Borders
    // (the symmetry cut among them, which must stay on the plane) and the frozen region's
    // border stay; no detail is lost: reprojection samples `source.surface`.
    const uint64_t coarse = static_cast<uint64_t>(options.coarseTrianglesPerQuad) * targetFaces;
    const Mesh* tri = &piece;
    Mesh coarsened;
    Mesh cut;
    if (coarse > 0 && piece.faceCount() > coarse) {
        const auto coarsenStart = Clock::now();
        DecimateOptions decimation;
        decimation.targetTriangles = coarse;
        decimation.keepFreezeBorder = options.keepFrozenBoundary && !piece.freeze.empty();
        decimation.cancel = control.cancel;
        DecimateResult coarser = decimate(piece, decimation);
        if (coarser.cancelled || control.cancelled()) {
            out.cancelled = true;
            return out;
        }
        if (!coarser.ok) {
            out.error = coarser.error;
            return out;
        }
        coarsened = std::move(coarser.mesh);
        tri = &coarsened;
        report.coarsenedTriangles += tri->faceCount();
        report.coarsenSeconds += std::chrono::duration<double>(Clock::now() - coarsenStart).count();
    }

    QuadRemeshInput input;
    if (options.keepFrozenBoundary && !tri->freeze.empty()) {
        FrozenBorder border = frozenBorder(*tri, targetFaces);
        cut = std::move(border.mesh);
        tri = &cut;
        input.constraints = std::move(border.constraints);
        report.frozenBorderEdges += input.constraints.featureEdges.size();
    }
    if (control.cancelled()) {
        out.cancelled = true;
        return out;
    }
    if (options.adaptiveDensity) {
        const auto densityStart = Clock::now();
        input.density = adaptiveDensity(*tri, targetFaces);
        report.densitySeconds += std::chrono::duration<double>(Clock::now() - densityStart).count();
    }
    input.triangles = tri;
    input.targetFaces = targetFaces;
    input.adaptive = options.adaptiveDensity;
    input.preserveSharp = options.preserveSharpEdges;
    // Open borders keep their shape; with symmetry the cut is one of them and must stay on
    // the plane for the halves to weld.
    input.preserveBoundary = true;
    if (!options.guideCurves.empty()) {
        applyGuides(*tri, options, targetFaces, input);
    }
    // QuadriFlow can leave a knot the untangling does not open (on the decimated Rabbit, one at
    // a paw: all of its top level's folds). Where it does, the piece is solved again with the
    // next seeds, at most kSeedAttempts in all (on pieces asked for kSeedRetryQuads or more), and
    // the attempt with the fewest folds left kept, then the one whose faces lie nearest the
    // surface: the same options and seed still give the same mesh.
    const float foldedCosine = options.preserveSharpEdges ? kFoldedCosineSharp : kFoldedCosine;
    std::optional<bake::SourceSurface> indexed;
    uint64_t bestFolds = 0;
    float bestDistance = 0.0f;
    const uint32_t attempts = seedRetries && targetFaces >= kSeedRetryQuads ? kSeedAttempts : 1;
    for (uint32_t attempt = 0; attempt < attempts; ++attempt) {
        input.seed = options.seed + attempt;
        report.seedRetries += attempt > 0 ? 1 : 0;
        QuadRemeshOutput quads = quadRemesh(input, control);
        if (quads.cancelled || control.cancelled()) {
            out.cancelled = true;
            return out;
        }
        if (!quads.ok) {
            if (attempt == 0) {
                out.error = quads.error;
                return out;
            }
            continue; // the attempt kept so far stands
        }
        Mesh base = std::move(quads.mesh);
        const CleanupStats cleanup = cleanQuadMesh(base);
        const Untangled untangled = untangleFolds(base, *tri, foldedCosine);
        float distance = 0.0f;
        if (attempt > 0 || untangled.folded > 0) {
            if (!indexed) {
                indexed.emplace();
                std::string error;
                if (!bake::buildSourceSurface(*tri, true, *indexed, error)) {
                    indexed.reset();
                }
            }
            distance = indexed ? farthestFaceCentre(base, *indexed) : 0.0f;
        }
        const bool better = attempt == 0 || untangled.folded < bestFolds ||
                            (untangled.folded == bestFolds && distance < bestDistance);
        if (better) {
            out.base = std::move(base);
            bestFolds = untangled.folded;
            bestDistance = distance;
            report.cleanup.degenerate += cleanup.degenerate;
            report.cleanup.duplicates += cleanup.duplicates;
            report.cleanup.nonManifold += cleanup.nonManifold;
            report.cleanup.unusedVertices += cleanup.unusedVertices;
            report.untangledVertices += untangled.moved;
        }
        if (bestFolds == 0) {
            break;
        }
    }
    out.solvedArea = surfaceArea(*tri);

    // The cage fit (cage_fit.h) against the piece's own full surface (not the coarsened one),
    // the frozen region's loop and open borders held, the symmetry cut kept on its plane.
    const auto fitStart = Clock::now();
    const auto side = static_cast<float>(std::sqrt(out.solvedArea / static_cast<double>(targetFaces)));
    CageFitOptions fitting;
    fitting.seam = options.symmetry;
    fitting.seamSnap = 0.25f * side;
    fitting.sharpDegrees = options.preserveSharpEdges ? kSharpDegrees : 0.0f;
    fitting.held = onFeatureEdges(out.base, *tri, input.constraints.featureEdges, kHeldOnLoop * side);
    const CageFit fit = fitCage(out.base, piece, fitting);
    report.cageFitVertices += fit.moved;
    report.cageFitUndone += fit.undone;
    report.cageFitSeconds += std::chrono::duration<double>(Clock::now() - fitStart).count();
    return out;
}

} // namespace cumadh::remesh
