#include "remesh/remesh.h"

#include "bake/correspondence.h"
#include "core/math/bounds.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/freeze_mask.h"
#include "core/mesh/normals.h"
#include "core/multires/subdivision.h"
#include "remesh/closest_point.h"
#include "remesh/decimate.h"
#include "remesh/frozen_border.h"
#include "remesh/guide_field.h"
#include "remesh/symmetry_cut.h"
#include "remesh/vertex_smoothing.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <new>
#include <string>
#include <utility>

namespace cumadh::remesh {
namespace {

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
constexpr float kFoldedCosine = 0.0f;          // cos 90 degrees
constexpr float kFoldedCosineSharp = -0.866f;  // cos 150 degrees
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
    for (int round = 0; round < kUntangleRounds; ++round) {
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            normals[f] = normalize(polygonNormalTimesTwoArea(mesh, f));
        }
        std::vector<char> knot(mesh.vertexCount(), 0);
        bool folded = false;
        for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
            const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
            if (faces.size() == 2 && dot(normals[faces[0]], normals[faces[1]]) < foldedCosine) {
                folded = true;
                for (const uint32_t f : faces) {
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
                moved[v] = 1;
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
    }
    return static_cast<uint64_t>(std::count(moved.begin(), moved.end(), char{1}));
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

std::string gigabytes(uint64_t bytes) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f GB", static_cast<double>(bytes) / 1e9);
    return text;
}

RemeshResult run(const RemeshSource& source, const RemeshOptions& options, ReprojectSettings levels,
                 const RemeshControl& control) {
    using Clock = std::chrono::steady_clock;
    RemeshResult result;
    RemeshReport& report = result.report;
    report.sourceFaces = source.surface.faceCount();
    const auto start = Clock::now();

    // TD-021: refuse a target the memory budget cannot hold before QuadriFlow pages the
    // machine (its own peak is not covered by the reprojection's level guard).
    if (levels.budget.cpuBytes != 0) {
        const uint64_t needed = estimateRemeshBytes(source.surface, options);
        const uint64_t held = levels.heldElsewhere + remeshSourceBytes(source.surface);
        if (held + needed > levels.budget.cpuBytes) {
            const uint64_t left = levels.budget.cpuBytes > held ? levels.budget.cpuBytes - held : 0;
            result.error = "a remesh to " + std::to_string(options.targetFaces) + " quads would need about " +
                           gigabytes(needed) + " of memory, and the memory budget (" +
                           gigabytes(levels.budget.cpuBytes) + ") leaves " + gigabytes(left) +
                           " beside the current mesh and its undo history: choose fewer target quads";
            return result;
        }
    }

    Mesh tri = triangulated(source.surface);
    if (tri.faceCount() == 0) {
        result.error = "the level has no faces to remesh";
        return result;
    }
    // A few triangles have no shape for quads to follow, and QuadriFlow spends seconds on
    // them for nothing (QA 2026-10: one triangle sat at 27 % for 8 s). A cube's 12 pass.
    if (tri.faceCount() < kMinimumRemeshTriangles) {
        result.error = "the level has only " + std::to_string(tri.faceCount()) +
                       (tri.faceCount() == 1 ? " triangle" : " triangles") +
                       ", too few to remesh (at least " + std::to_string(kMinimumRemeshTriangles) +
                       " are needed): add a subdivision level first, or remesh a larger model";
        return result;
    }
    const Aabb bounds = boundsOf(tri.positions);
    const float diagonal = length(bounds.size());
    // A surface with no area has nothing to place quads on, and QuadriFlow's set-up would
    // split its edges without end (a target edge length of 0). Positions are floats, which
    // resolve about 6e-8 (2^-24) of the diagonal: a strip one rounding step wide along the
    // whole diagonal has an area of about 6e-8 x diagonal^2. Below 1e-10 x diagonal^2, some
    // 600 times less, the surface is flat to rounding everywhere (its vertices on a line or
    // at a point), and no surface a float can give a width is refused.
    constexpr double kMinRelativeArea = 1e-10;
    const double diagonalSquared = static_cast<double>(diagonal) * static_cast<double>(diagonal);
    if (surfaceArea(tri) <= kMinRelativeArea * diagonalSquared) {
        result.error = "the surface has no area to remesh: its faces have collapsed to lines or points";
        return result;
    }
    // A level coarser than the target, once it has passed the checks above (fix request
    // C-002): its flat polygons are larger than the new quads, so the quads would copy every
    // crease between them, and the fan triangulation splits mirrored quads along unmirrored
    // diagonals, so a symmetric shape's two sides would crease differently (the tutorial
    // head's eye sockets). The level is first smoothed by Catmull-Clark steps, as its
    // subdivision levels would be, until it has the target's faces: the remesh then follows
    // the smooth surface the levels approach, and reprojection samples the same. Not with
    // sharp edges kept: there the level's creases are what the user asked to keep.
    const Mesh* surface = &source.surface;
    Mesh smoothed;
    if (!options.preserveSharpEdges) {
        for (uint32_t step = 0; step < kMaxSmoothingSteps && quadEquivalent(*surface) < options.targetFaces;
             ++step) {
            SubdivisionResult finer = subdivide(*surface, surface->positions);
            if (!finer.ok()) {
                break; // topology OpenSubdiv refuses: remesh the level as it is
            }
            smoothed = std::move(finer.mesh);
            surface = &smoothed;
            report.smoothingSteps = step + 1;
        }
    }
    if (report.smoothingSteps > 0) {
        tri = triangulated(*surface);
        if (levels.sourceQuads == 0) {
            levels.sourceQuads = quadEquivalent(source.surface); // the user's level sets the automatic levels
        }
    }
    if (control.cancelled()) {
        result.cancelled = true;
        return result;
    }

    uint32_t targetFaces = std::max<uint32_t>(options.targetFaces, 4);
    if (options.symmetry) {
        const float low = options.symmetry->signedDistance(bounds.min);
        const float high = options.symmetry->signedDistance(bounds.max);
        if (!(low < 0.0f && high > 0.0f)) {
            result.error = "the mesh does not cross the symmetry plane";
            return result;
        }
        tri = cutAtPlane(tri, *options.symmetry, 1e-6f * diagonal);
        if (tri.faceCount() == 0) {
            result.error = "nothing of the mesh lies on the positive side of the symmetry plane";
            return result;
        }
        targetFaces = std::max<uint32_t>(targetFaces / 2, 2);
    }

    // Pre-coarsening (ADR-024 amendment): QuadriFlow's time grows with the mesh it solves
    // on, which it never makes coarser than about 10 triangles per target quad (it splits
    // longer edges), so a 2 M-triangle scan to 20 k quads is first decimated to 10 per quad.
    // Only a source over four times that is decimated: below, the decimation's time is not
    // won back. Borders (the symmetry cut among them, which must stay on the plane) and the
    // frozen region's border stay; no detail is lost: reprojection samples `source.surface`.
    const uint64_t coarse = static_cast<uint64_t>(options.coarseTrianglesPerQuad) * targetFaces;
    if (coarse > 0 && tri.faceCount() > 4 * coarse) {
        const auto coarsenStart = Clock::now();
        DecimateOptions decimation;
        decimation.targetTriangles = coarse;
        decimation.keepFreezeBorder = options.keepFrozenBoundary && !tri.freeze.empty();
        decimation.cancel = control.cancel;
        DecimateResult coarser = decimate(tri, decimation);
        if (coarser.cancelled || control.cancelled()) {
            result.cancelled = true;
            return result;
        }
        if (!coarser.ok) {
            result.error = coarser.error;
            return result;
        }
        tri = std::move(coarser.mesh);
        report.coarsenedTriangles = tri.faceCount();
        report.coarsenSeconds = std::chrono::duration<double>(Clock::now() - coarsenStart).count();
    }

    QuadRemeshInput input;
    if (options.keepFrozenBoundary && !tri.freeze.empty()) {
        FrozenBorder border = frozenBorder(tri, targetFaces);
        tri = std::move(border.mesh);
        input.constraints = std::move(border.constraints);
        report.frozenBorderEdges = input.constraints.featureEdges.size();
    }
    if (control.cancelled()) {
        result.cancelled = true;
        return result;
    }
    if (options.adaptiveDensity) {
        input.density = curvatureDensity(tri, targetFaces);
    }
    input.triangles = &tri;
    input.targetFaces = targetFaces;
    input.adaptive = options.adaptiveDensity;
    input.preserveSharp = options.preserveSharpEdges;
    // Open borders keep their shape; with symmetry the cut is one of them and must stay on
    // the plane for the halves to weld.
    input.preserveBoundary = true;
    input.seed = options.seed;
    if (!options.guideCurves.empty()) {
        applyGuides(tri, options, targetFaces, input);
    }
    QuadRemeshOutput quads = quadRemesh(input, part(control, 0.0, 0.55));
    if (quads.cancelled || control.cancelled()) {
        result.cancelled = true;
        return result;
    }
    if (!quads.ok) {
        result.error = quads.error;
        return result;
    }
    Mesh base = std::move(quads.mesh);
    report.cleanup = cleanQuadMesh(base);
    report.untangledVertices =
        untangleFolds(base, tri, options.preserveSharpEdges ? kFoldedCosineSharp : kFoldedCosine);
    if (options.symmetry) {
        // A quad of the target's size has sides of about sqrt(area / faces); a border
        // vertex within a quarter of that of the plane belongs on it.
        const float side = static_cast<float>(std::sqrt(surfaceArea(tri) / static_cast<double>(targetFaces)));
        report.unweldedSeam = mirrorAndWeld(base, *options.symmetry, 0.25f * side);
        const CleanupStats again = cleanQuadMesh(base);
        report.cleanup.degenerate += again.degenerate;
        report.cleanup.duplicates += again.duplicates;
        report.cleanup.nonManifold += again.nonManifold;
        report.cleanup.unusedVertices += again.unusedVertices;
    }
    report.base = measureMesh(base);
    if (base.faceCount() == 0) {
        result.error = "the remesher produced no faces: the target may be too low for the mesh, or the shape "
                       "too thin or flat";
        return result;
    }
    control.report(0.6);
    report.quadSeconds = std::chrono::duration<double>(Clock::now() - start).count();

    if (options.levels > 0) {
        levels.levels = options.levels;
    }
    const auto reprojectStart = Clock::now();
    ReprojectResult reprojected = reproject(std::move(base), *surface, levels, part(control, 0.6, 1.0));
    report.reprojectSeconds = std::chrono::duration<double>(Clock::now() - reprojectStart).count();
    report.levels = reprojected.levels;
    report.wantedLevels = reprojected.wantedLevels;
    report.limitedByMemory = reprojected.limitedByMemory;
    report.samples = reprojected.samples;
    report.nearestFallbacks = reprojected.nearestFallbacks;
    if (reprojected.cancelled) {
        result.cancelled = true;
        return result;
    }
    if (!reprojected.ok) {
        result.error = reprojected.error;
        return result;
    }
    result.mesh = std::move(reprojected.mesh);
    result.ok = true;
    return result;
}

} // namespace

uint64_t remeshTriangleCount(const Mesh& surface) {
    uint64_t triangles = 0;
    for (const Face& face : surface.faces) {
        triangles += face.cornerCount >= 3 ? face.cornerCount - 2 : 0;
    }
    return triangles;
}

uint64_t remeshSourceBytes(const Mesh& surface) {
    // takeSource copies these four arrays, so the copy holds their sizes, not capacities.
    return surface.positions.size() * sizeof(Vec3) + surface.faces.size() * sizeof(Face) +
           surface.corners.size() * sizeof(uint32_t) + surface.freeze.size() * sizeof(float);
}

uint64_t estimateRemeshBytes(const Mesh& surface, const RemeshOptions& options) {
    return estimateRemeshBytes(remeshTriangleCount(surface), options);
}

uint64_t estimateRemeshBytes(uint64_t triangles, const RemeshOptions& options) {
    // Fitted to cumadh_remesh_bench's peaks (Windows release, peak commit charge above the start;
    // 200 to 200 000 quads on 4 k to 2 M triangles; TECHNICAL_DEBT.md TD-021): about 36 kB a
    // target quad (QuadriFlow's split mesh, its hierarchy, the flow graphs and the output) and
    // 0.6 kB a triangle QuadriFlow solves on, with no fixed part worth the name. Each term is
    // rounded up by a quarter or more, so the estimate is 18-37 % above every peak measured
    // from 2 000 quads up (7.6 GiB measured at 200 000 quads on 2 M triangles, 9.8 GiB
    // estimated); the source term covers the triangulated copy and the decimation's quadrics.
    constexpr uint64_t kBytesPerTargetQuad = 44'000;
    constexpr uint64_t kBytesPerSolvedTriangle = 800;
    constexpr uint64_t kBytesPerSourceTriangle = 64;
    constexpr uint64_t kFixedBytes = 8u << 20;
    const uint64_t target = std::max<uint32_t>(options.targetFaces, 4);
    // Pre-coarsening as run() does it (symmetry halves both the target and the triangles, so
    // the whole mesh and target are an upper bound).
    const uint64_t coarse = static_cast<uint64_t>(options.coarseTrianglesPerQuad) * target;
    const uint64_t solved = coarse > 0 && triangles > 4 * coarse ? coarse : triangles;
    return kFixedBytes + kBytesPerSourceTriangle * triangles + kBytesPerSolvedTriangle * solved +
           kBytesPerTargetQuad * target;
}

uint32_t largestRemeshTarget(uint64_t triangles, uint64_t availableBytes, const RemeshOptions& options,
                             uint32_t ceiling) {
    // The estimate grows with the target (more quads, and pre-coarsening solves on no fewer
    // triangles), so the largest target that fits is found by bisection.
    RemeshOptions trial = options;
    const auto fits = [&](uint32_t target) {
        trial.targetFaces = target;
        return estimateRemeshBytes(triangles, trial) <= availableBytes;
    };
    if (ceiling == 0 || !fits(1)) {
        return 0;
    }
    if (fits(ceiling)) {
        return ceiling;
    }
    uint32_t low = 1;        // fits
    uint32_t high = ceiling; // does not
    while (high - low > 1) {
        const uint32_t middle = low + (high - low) / 2;
        (fits(middle) ? low : high) = middle;
    }
    return low;
}

RemeshSource takeSource(const MultiresMesh& mesh, std::size_t level) {
    RemeshSource source;
    source.level = level == kHighestLevel ? mesh.highestLevel() : std::min(level, mesh.highestLevel());
    const Mesh& surface = mesh.level(source.level);
    source.surface.positions = surface.positions;
    source.surface.faces = surface.faces;
    source.surface.corners = surface.corners;
    source.surface.freeze = surface.freeze;
    return source;
}

RemeshResult remeshSurface(const RemeshSource& source, const RemeshOptions& options, ReprojectSettings levels,
                           const RemeshControl& control) {
    try {
        return run(source, options, std::move(levels), control);
    } catch (const std::bad_alloc&) {
        RemeshResult result;
        result.error = "out of memory";
        return result;
    } catch (const std::exception& e) {
        RemeshResult result;
        result.error = e.what();
        return result;
    }
}

} // namespace cumadh::remesh
