#include "remesh/remesh_piece.h"

#include "bake/correspondence.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/freeze_mask.h"
#include "core/mesh/normals.h"
#include "remesh/closest_point.h"
#include "remesh/decimate.h"
#include "remesh/frozen_border.h"
#include "remesh/guide_field.h"
#include "remesh/vertex_smoothing.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cumadh::remesh {
namespace {

// Adaptive density (RemeshOptions::adaptiveDensity, ADR-024): more quads where the
// surface curves more. The relative curvature (core/mesh/freeze_mask.h, dimensionless:
// a sphere reads about 1) is smoothed over about a quad's width and taken relative to its
// mean; the density is 1 plus that, at most 5: a part curving like the average gets twice
// the quads per area of a flat one.
std::vector<float> curvatureDensity(const Mesh& tri, uint32_t targetFaces) {
    std::vector<float> curvature =
        smoothVertexValues(tri, relativeCurvature(tri), quadScale(tri, targetFaces).passes);
    double mean = 0.0;
    for (const float k : curvature) {
        mean += static_cast<double>(k) / static_cast<double>(curvature.size());
    }
    for (float& k : curvature) {
        k = mean > 0.0 ? 1.0f + std::min(4.0f, static_cast<float>(k / mean)) : 1.0f;
    }
    return curvature;
}

// Guide curves (RemeshOptions::guideCurves, ADR-026): orientation constraints for the whole
// curve band (FieldConstraints::guides), hard within half a quad of a curve and easing out
// at two quads; and, with guideDensity above 1, that much more density wanted along the
// curves with the same weight (adaptive density, which this turns on). With symmetry only
// one half is remeshed: a curve on the other half is mirrored onto it.
void applyGuides(const Mesh& tri, const RemeshOptions& options, uint32_t targetFaces,
                 QuadRemeshInput& input) {
    std::vector<std::vector<Vec3>> curves = options.guideCurves;
    if (options.symmetry) {
        for (std::size_t c = 0, count = curves.size(); c < count; ++c) {
            std::vector<Vec3> mirrored = curves[c];
            for (Vec3& p : mirrored) {
                p = options.symmetry->reflect(p);
            }
            curves.push_back(std::move(mirrored));
        }
    }
    const auto side = static_cast<float>(std::sqrt(surfaceArea(tri) / static_cast<double>(targetFaces)));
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
                const float w =
                    guideWeight(closest.distance, input.constraints.guideBand, input.constraints.guideReach);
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
// moved, counted once each.
constexpr float kFoldedCosine = 0.0f;         // cos 90 degrees
constexpr float kFoldedCosineSharp = -0.866f; // cos 150 degrees
constexpr int kUntangleRounds = 20;
constexpr int kUntangleRings = 2;
constexpr int kUntanglePasses = 32;

uint64_t untangleFolds(Mesh& mesh, const Mesh& surface, float foldedCosine) {
    if (mesh.faceCount() == 0) {
        return 0;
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
        return 0;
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
    return static_cast<uint64_t>(std::count(moved.begin(), moved.end(), char{1}));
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
                        RemeshReport& report, const RemeshControl& control) {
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
    // QuadriFlow leaves a knot at a paw that the untangling does not open (folded edges 4 to 126). Borders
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
        input.density = curvatureDensity(*tri, targetFaces);
    }
    input.triangles = tri;
    input.targetFaces = targetFaces;
    input.adaptive = options.adaptiveDensity;
    input.preserveSharp = options.preserveSharpEdges;
    // Open borders keep their shape; with symmetry the cut is one of them and must stay on
    // the plane for the halves to weld.
    input.preserveBoundary = true;
    input.seed = options.seed;
    if (!options.guideCurves.empty()) {
        applyGuides(*tri, options, targetFaces, input);
    }
    QuadRemeshOutput quads = quadRemesh(input, control);
    if (quads.cancelled || control.cancelled()) {
        out.cancelled = true;
        return out;
    }
    if (!quads.ok) {
        out.error = quads.error;
        return out;
    }
    out.base = std::move(quads.mesh);
    const CleanupStats cleanup = cleanQuadMesh(out.base);
    report.cleanup.degenerate += cleanup.degenerate;
    report.cleanup.duplicates += cleanup.duplicates;
    report.cleanup.nonManifold += cleanup.nonManifold;
    report.cleanup.unusedVertices += cleanup.unusedVertices;
    report.untangledVertices +=
        untangleFolds(out.base, *tri, options.preserveSharpEdges ? kFoldedCosineSharp : kFoldedCosine);
    out.solvedArea = surfaceArea(*tri);

    return out;
}

} // namespace cumadh::remesh
