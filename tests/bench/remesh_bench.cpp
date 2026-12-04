// cumadh_remesh_bench: PRD M5's remesh musts on a generated scan (ADR-024):
//   "Remesh of a 2 M-tri scan to 20 k quads completes < 30 s; output >= 98 % quads; no
//    non-manifold edges."
//   "Reprojected detail after remesh differs from source by < 0.2 % bbox diagonal."
// Remeshes the scan (tests/remesh/remesh_test_meshes.h) through the whole pipeline
// (remesh::remeshSurface: QuadriFlow, clean-up, reprojection) and prints one JSON object:
// the time of each part, the new base's statistics, the deviation of the reprojected top
// level from the scan both ways, and whether each criterion passes. The remesh time the
// first must bounds is the quad remesh (QuadriFlow and its clean-up); the reprojection's
// time is reported beside it. The full run is by hand in a release build
// (docs/STATUS.md); ctest runs a small mesh end to end.
//
// It also reports the process's peak memory through the quad remesh (steps 2-4, before
// reprojection) above what it used before the remesh started: the measurement behind
// remesh::estimateRemeshBytes (TD-021).
//
//   cumadh_remesh_bench [--triangles 2000000] [--faces 20000] [--seed 1] [--levels 0]
//                    [--coarse <triangles per quad, 0: no pre-coarsening>] [--no-deviation]

#include "core/math/bounds.h"
#include "platform/process_memory.h"
#include "remesh/remesh.h"
#include "remesh_test_meshes.h"
#include "remesh_test_support.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

using namespace cumadh;

int main(int argc, char** argv) {
    uint64_t triangles = 2'000'000;
    uint32_t faces = 20'000;
    uint32_t seed = 1;
    uint32_t levels = 0;
    bool deviation = true;
    uint32_t coarse = remesh::kCoarseTrianglesPerQuad;
    for (int i = 1; i < argc; ++i) {
        const bool more = i + 1 < argc;
        if (std::strcmp(argv[i], "--triangles") == 0 && more) {
            triangles = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--faces") == 0 && more) {
            faces = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--seed") == 0 && more) {
            seed = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--levels") == 0 && more) {
            levels = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--coarse") == 0 && more) {
            coarse = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--no-deviation") == 0) {
            deviation = false;
        }
    }
    constexpr double kMiB = 1024.0 * 1024.0;
    const auto now = [] { return std::chrono::steady_clock::now(); };
    const auto seconds = [](auto a, auto b) { return std::chrono::duration<double>(b - a).count(); };

    const auto t0 = now();
    remesh::RemeshSource source;
    source.surface = remesh_test::makeScanLikeMesh(triangles, seed);
    const auto t1 = now();
    remesh::RemeshOptions options;
    options.targetFaces = faces;
    options.seed = seed;
    if (levels > 0) {
        options.levels = levels; // 0: automatic
    }
    options.coarseTrianglesPerQuad = coarse;
    // Peak memory: the high-water mark when reprojection starts (progress 0.6) minus the
    // memory in use before the remesh (the scan itself).
    const auto memory = [] { return platform::processMemory().value_or(platform::ProcessMemory{}); };
    const uint64_t startBytes = memory().usedBytes;
    uint64_t quadPeakBytes = 0;
    remesh::RemeshControl control;
    control.progress = [&](double fraction) {
        if (fraction >= 0.6 && quadPeakBytes == 0) {
            quadPeakBytes = memory().peakBytes;
        }
        std::fprintf(stderr, "%.3f s: %.3f\n", seconds(t1, now()), fraction);
    };
    const remesh::RemeshResult result = remesh::remeshSurface(source, options, {}, control);
    const auto t2 = now();
    if (!result.ok) {
        std::printf("{\"error\": \"%s\"}\n", result.error.c_str());
        return 1;
    }
    const remesh::RemeshReport& r = result.report;
    const double diagonal = length(boundsOf(source.surface.positions).size());
    remesh_test::Deviation d{-1.0, -1.0};
    double deviationSeconds = 0.0;
    if (deviation) {
        const auto t3 = now();
        d = remesh_test::twoSidedDeviation(result.mesh->level(result.mesh->highestLevel()), source.surface);
        deviationSeconds = seconds(t3, now());
    }
    // A timing target counts as met within 10 % of it (PRD §5, user decision 2026-11-27).
    const bool timePass = r.quadSeconds < 30.0 * 1.10;
    const bool quadPass = r.base.quadFraction() >= 0.98;
    const bool manifoldPass = r.base.nonManifoldEdges == 0;
    const bool detailPass = deviation && d.max < 0.002 * diagonal;
    std::printf(
        "{\"input_triangles\": %zu, \"input_vertices\": %u, \"target_faces\": %u, \"threads\": %u, "
        "\"coarsened_triangles\": %llu, \"coarsen_s\": %.3f, \"start_mib\": %.1f, "
        "\"quad_peak_above_start_mib\": %.1f, \"quad_estimate_mib\": %.1f, "
        "\"generate_s\": %.3f, \"quad_remesh_s\": %.3f, \"cage_fit_s\": %.3f, \"reproject_s\": %.3f, "
        "\"total_s\": %.3f, "
        "\"base\": {\"faces\": %llu, \"quads\": %llu, \"triangles\": %llu, \"quad_fraction\": %.5f, "
        "\"non_manifold_edges\": %llu, \"boundary_edges\": %llu, \"inconsistent_edges\": %llu}, "
        "\"removed\": {\"degenerate\": %llu, \"duplicates\": %llu, \"non_manifold\": %llu}, "
        "\"levels\": %u, \"top_faces\": %u, \"samples\": %llu, \"nearest_fallbacks\": %llu, "
        "\"deviation_percent_of_diagonal\": {\"max\": %.5f, \"mean\": %.6f, \"measured_in_s\": %.2f}, "
        "\"pass\": {\"time_under_30_s\": %s, \"quads_98_percent\": %s, \"no_non_manifold_edges\": %s, "
        "\"detail_under_0_2_percent\": %s}}\n",
        source.surface.faces.size(), source.surface.vertexCount(), faces, std::thread::hardware_concurrency(),
        static_cast<unsigned long long>(r.coarsenedTriangles), r.coarsenSeconds, startBytes / kMiB,
        quadPeakBytes > startBytes ? static_cast<double>(quadPeakBytes - startBytes) / kMiB : 0.0,
        static_cast<double>(remesh::estimateRemeshBytes(source.surface, options)) / kMiB, seconds(t0, t1),
        r.quadSeconds, r.cageFitSeconds, r.reprojectSeconds, seconds(t1, t2),
        static_cast<unsigned long long>(r.base.faces()), static_cast<unsigned long long>(r.base.quads),
        static_cast<unsigned long long>(r.base.triangles), r.base.quadFraction(),
        static_cast<unsigned long long>(r.base.nonManifoldEdges),
        static_cast<unsigned long long>(r.base.boundaryEdges),
        static_cast<unsigned long long>(r.base.inconsistentEdges),
        static_cast<unsigned long long>(r.cleanup.degenerate),
        static_cast<unsigned long long>(r.cleanup.duplicates),
        static_cast<unsigned long long>(r.cleanup.nonManifold), r.levels,
        result.mesh->level(result.mesh->highestLevel()).faceCount(),
        static_cast<unsigned long long>(r.samples), static_cast<unsigned long long>(r.nearestFallbacks),
        deviation ? 100.0 * d.max / diagonal : -1.0, deviation ? 100.0 * d.mean / diagonal : -1.0,
        deviationSeconds, timePass ? "true" : "false", quadPass ? "true" : "false",
        manifoldPass ? "true" : "false", deviation ? (detailPass ? "true" : "false") : "null");
    return timePass && quadPass && manifoldPass && (detailPass || !deviation) ? 0 : 2;
}
