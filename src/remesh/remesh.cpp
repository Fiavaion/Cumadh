#include "remesh/remesh.h"

#include "core/math/bounds.h"
#include "core/multires/subdivision.h"
#include "remesh/mesh_pieces.h"
#include "remesh/remesh_piece.h"
#include "remesh/symmetry_cut.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <new>
#include <optional>
#include <string>
#include <utility>

namespace cumadh::remesh {
namespace {

// A piece of a model of several that QuadriFlow gives fewer than this share of its target is
// remeshed again finer (run()).
constexpr double kPieceShortfall = 0.6;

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

    // Per piece (ADR-024 amendment "Per piece"): a model of several separate shells (the
    // Skull starter's cranium, jaw and 28 teeth) is remeshed one piece at a time, each with
    // its area's share of the target and at least kMinimumPieceQuads, so a tooth is not a
    // blob of a few quads or lost, and the untangling snaps each piece back onto its own
    // surface only. One piece goes through exactly as the whole surface did before.
    const double cutArea = surfaceArea(tri);
    const MeshPieces pieces = findPieces(tri);
    std::vector<Mesh> parts;
    std::vector<uint32_t> targets;
    if (pieces.count <= 1) {
        parts.push_back(std::move(tri));
        targets.push_back(targetFaces);
    } else {
        std::vector<double> areas;
        for (uint32_t p = 0; p < pieces.count; ++p) {
            parts.push_back(extractPiece(tri, pieces, p));
            areas.push_back(surfaceArea(parts.back()));
        }
        targets = pieceTargets(areas, targetFaces, kMinimumPieceQuads);
        tri = Mesh();
    }
    report.pieces = static_cast<uint32_t>(parts.size());
    uint64_t targetSum = 0;
    for (const uint32_t t : targets) {
        targetSum += t;
    }
    // With symmetry, a piece the plane cut must come out of QuadriFlow with its cut still an
    // open border on the plane, or its halves cannot weld: QuadriFlow can close a small cut
    // (the Skull starter's jaw, a 72-edge loop at 764 quads, came out closed and stayed two
    // pieces). Such a piece is treated as one QuadriFlow failed on.
    const float seamSnap = 0.25f * static_cast<float>(std::sqrt(cutArea / static_cast<double>(targetFaces)));
    std::vector<Mesh> bases;
    bases.reserve(parts.size());
    double solvedArea = 0.0;
    uint64_t targetDone = 0;
    for (std::size_t p = 0; p < parts.size(); ++p) {
        const double from = 0.55 * static_cast<double>(targetDone) / static_cast<double>(targetSum);
        targetDone += targets[p];
        const double to = 0.55 * static_cast<double>(targetDone) / static_cast<double>(targetSum);
        // A piece of a few triangles has no shape for quads to follow: it is kept as it is.
        if (parts.size() > 1 && parts[p].faceCount() < kMinimumRemeshTriangles) {
            ++report.keptPieces;
            solvedArea += surfaceArea(parts[p]);
            bases.push_back(std::move(parts[p]));
            continue;
        }
        const bool cutByPlane = options.symmetry && hasSeam(parts[p], *options.symmetry, 1e-6f * diagonal);
        const auto usable = [&](const PieceRemesh& r) {
            return r.error.empty() && r.base.faceCount() > 0 &&
                   (!cutByPlane || hasSeam(r.base, *options.symmetry, seamSnap));
        };
        const auto shortOf = [&](const PieceRemesh& r, uint32_t asked) {
            return !usable(r) ||
                   static_cast<double>(r.base.faceCount()) < kPieceShortfall * static_cast<double>(asked);
        };
        PieceRemesh piece = remeshPiece(parts[p], targets[p], options, part(control, from, to));
        addPieceTimes(report, piece.report);
        // QuadriFlow can still give a small piece no faces, or far fewer than asked, the rest
        // of its shape collapsed (on the Skull's thin incisors, 74 to 110 quads of 200, the
        // well-formed teeth 70 % or more), or close its cut (above): such a piece is
        // remeshed again, at most twice, each time asking for what the last attempt's yield
        // says should give its target (retryTarget, mesh_pieces.h), never again for a count that
        // already gave nothing usable. The usable attempt with the most faces, but no more than
        // kRetryCeiling times the target, is kept; when only larger attempts are usable, the
        // smallest of them (with symmetry the Skull's jaw closes its cut at its 764 quads and
        // stays open only at 1 528 asked, 1 782 made); failing all, the piece is kept as its
        // triangles rather than lost. Shortness is always measured against the piece's own
        // target: measured against the doubled ask, a retry could go on to four times. A single
        // piece reports its failure, as before.
        const auto ceiling = static_cast<uint64_t>(kRetryCeiling * static_cast<double>(targets[p]));
        uint32_t asked = targets[p];
        uint32_t got = usable(piece) ? piece.base.faceCount() : 0;
        uint32_t unusableAsk = got == 0 ? asked : 0; // the largest ask that gave nothing usable
        std::optional<PieceRemesh> over;             // the smallest usable attempt past the ceiling
        for (uint32_t retry = 1; parts.size() > 1 && retry <= 2 && !piece.cancelled; ++retry) {
            if (!shortOf(piece, targets[p])) {
                break;
            }
            asked = retryTarget(targets[p], asked, got);
            if (asked <= unusableAsk) {
                break;
            }
            PieceRemesh finer = remeshPiece(parts[p], asked, options, part(control, from, to), false);
            addPieceTimes(report, finer.report);
            got = usable(finer) ? finer.base.faceCount() : 0;
            unusableAsk = got == 0 ? std::max(unusableAsk, asked) : unusableAsk;
            if (finer.cancelled || (usable(finer) && finer.base.faceCount() <= ceiling &&
                                    (!usable(piece) || finer.base.faceCount() > piece.base.faceCount()))) {
                piece = std::move(finer);
            } else if (usable(finer) && finer.base.faceCount() > ceiling &&
                       (!over || finer.base.faceCount() < over->base.faceCount())) {
                over = std::move(finer);
            }
        }
        if (!piece.cancelled && !usable(piece) && over) {
            piece = std::move(*over);
        }
        if (piece.cancelled || control.cancelled()) {
            result.cancelled = true;
            return result;
        }
        if (parts.size() > 1 && !usable(piece)) {
            ++report.keptPieces;
            solvedArea += surfaceArea(parts[p]);
            bases.push_back(std::move(parts[p]));
            continue;
        }
        if (!piece.error.empty()) {
            result.error = piece.error;
            return result;
        }
        addPieceCounts(report, piece.report); // the kept attempt's only (remesh_piece.h)
        solvedArea += piece.solvedArea;
        bases.push_back(std::move(piece.base));
    }
    parts.clear();
    Mesh base = bases.size() == 1 ? std::move(bases.front()) : joinPieces(bases);
    bases.clear();
    if (options.symmetry) {
        // A quad of the target's size has sides of about sqrt(area / faces); a border
        // vertex within a quarter of that of the plane belongs on it.
        const float side = static_cast<float>(std::sqrt(solvedArea / static_cast<double>(targetFaces)));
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
    report.regionFallbacks = reprojected.regionFallbacks;
    report.nearestFallbacks = reprojected.nearestFallbacks;
    report.reprojectSpikes = reprojected.spikes;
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
    // estimated); the source term covers the triangulated copy and the decimation's quadrics,
    // and since the remesh rework most likely the cage fit's search structure over the full
    // piece (cage_fit.h; not measured stage by stage): the peak at 20 000 quads on 2 M
    // triangles rose from 816 to 1 309 MiB, about 260 B a source triangle, so the term went
    // from 64 to 352 B (1 670 MiB estimated, 28 % above).
    constexpr uint64_t kBytesPerTargetQuad = 44'000;
    constexpr uint64_t kBytesPerSolvedTriangle = 800;
    constexpr uint64_t kBytesPerSourceTriangle = 352;
    constexpr uint64_t kFixedBytes = 8u << 20;
    const uint64_t target = std::max<uint32_t>(options.targetFaces, 4);
    // Pre-coarsening as run() does it (symmetry halves both the target and the triangles, so
    // the whole mesh and target are an upper bound).
    const uint64_t coarse = static_cast<uint64_t>(options.coarseTrianglesPerQuad) * target;
    const uint64_t solved = coarse > 0 && triangles > coarse ? coarse : triangles;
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
