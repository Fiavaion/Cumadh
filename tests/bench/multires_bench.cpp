// cumadh_multires_bench: subdivides a base mesh level by level and compares the process's
// real memory with MultiresMesh's estimate (PRD M2: "Subdivide a 10 k-quad base to
// level 6 (about 41 M) without exceeding the memory estimate by > 10 %").
//
//   cumadh_multires_bench [--levels N] [--ring R --tube T] [--triangles 1] [--uvs 1]
//                      [--ignore-available 1]
//
// The base is a torus of R x T quads (default 100 x 100 = 10 000); --triangles 1 splits
// each quad in two, --uvs 1 gives it per-corner UVs with a seam around the ring and
// the tube (for calibrating the estimate on other element ratios). Before each level
// the bench checks the estimate (new level + build transient) against the RAM the OS
// reports available and stops, saying so, if it would not fit; --ignore-available 1
// goes on anyway and lets the OS page (Windows private bytes and the macOS footprint
// still count paged-out memory, so the comparison holds; it only gets slower). Per level it prints
// one JSON object: the estimate, the growth of the level arrays' capacities, and the
// process's used and peak memory growth (platform/process_memory.h), then the time
// to bring every level up to date after an edit of level 1, re-smoothing only what the
// edit reaches and then everything (ADR-009). Exit code 0 unless something failed. Run
// it from a release build; debug heaps add their own overhead.

#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "platform/process_memory.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

double secondsSince(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

double mib(uint64_t bytes) { return static_cast<double>(bytes) / (1024.0 * 1024.0); }
double mib(int64_t bytes) { return static_cast<double>(bytes) / (1024.0 * 1024.0); }

int64_t difference(uint64_t after, uint64_t before) {
    return static_cast<int64_t>(after) - static_cast<int64_t>(before);
}

} // namespace

int main(int argc, char** argv) {
    int levels = 6;
    uint32_t ring = 100;
    uint32_t tube = 100;
    bool triangles = false;
    bool uvs = false;
    bool ignoreAvailable = false;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string option = argv[i];
        const unsigned long value = std::strtoul(argv[i + 1], nullptr, 10);
        if (option == "--levels") {
            levels = static_cast<int>(value);
        } else if (option == "--ring") {
            ring = static_cast<uint32_t>(value);
        } else if (option == "--tube") {
            tube = static_cast<uint32_t>(value);
        } else if (option == "--triangles") {
            triangles = value != 0;
        } else if (option == "--uvs") {
            uvs = value != 0;
        } else if (option == "--ignore-available") {
            ignoreAvailable = value != 0;
        } else {
            std::fprintf(stderr, "unknown option %s\n", option.c_str());
            return 2;
        }
    }

    const std::optional<cumadh::platform::ProcessMemory> start = cumadh::platform::processMemory();
    const std::optional<cumadh::platform::SystemMemory> system = cumadh::platform::systemMemory();
    if (!start || !system) {
        std::fprintf(stderr, "the OS does not report memory use\n");
        return 1;
    }
    cumadh::Mesh base = cumadh::makeTorus(ring, tube, 1.0f, 0.35f);
    if (uvs) {
        // (i / ring, j / tube) per corner; the corners that wrap round get 1, not 0.
        base.uvs.resize(base.corners.size());
        for (uint32_t f = 0; f < base.faceCount(); ++f) {
            const uint32_t i = f / tube;
            const uint32_t j = f % tube;
            const float u0 = float(i) / float(ring);
            const float u1 = float(i + 1) / float(ring);
            const float v0 = float(j) / float(tube);
            const float v1 = float(j + 1) / float(tube);
            const uint32_t c = base.faces[f].firstCorner;
            base.uvs[c] = {u0, v0};
            base.uvs[c + 1] = {u1, v0};
            base.uvs[c + 2] = {u1, v1};
            base.uvs[c + 3] = {u0, v1};
        }
    }
    if (triangles) {
        cumadh::Mesh split;
        split.positions = base.positions;
        for (uint32_t f = 0; f < base.faceCount(); ++f) {
            const std::span<const uint32_t> v = base.faceVertices(f);
            const uint32_t c = base.faces[f].firstCorner;
            split.addFace({v[0], v[1], v[2]});
            split.addFace({v[0], v[2], v[3]});
            if (uvs) {
                split.uvs.insert(split.uvs.end(), {base.uvs[c], base.uvs[c + 1], base.uvs[c + 2], base.uvs[c],
                                                   base.uvs[c + 2], base.uvs[c + 3]});
            }
        }
        base = std::move(split);
    }
    std::printf("{\"base\":\"torus %ux%u%s%s\",\"faces\":%u,\"ramTotalMiB\":%.0f,\"ramAvailableMiB\":%.0f}\n",
                ring, tube, triangles ? " triangles" : " quads", uvs ? " with UVs" : "", base.faceCount(),
                mib(system->totalBytes), mib(system->availableBytes));

    cumadh::MultiresMesh mesh(std::move(base));
    const uint64_t baseUsed = cumadh::platform::processMemory()->usedBytes;
    uint64_t estimatedTotal = 0;
    uint64_t shownBvh = 0; // only the shown level keeps a BVH
    for (int k = 1; k <= levels; ++k) {
        const cumadh::MemoryEstimate estimate = mesh.estimateNextLevel();
        const uint64_t available = cumadh::platform::systemMemory()->availableBytes;
        // The level keeps its arrays and, while shown, its BVH; the previous level's BVH
        // is freed at the same time, so growth runs slightly under this.
        const uint64_t retained = estimate.cpuBytes + estimate.bvhBytes;
        if (!ignoreAvailable && retained + estimate.transientBytes > available / 10 * 9) {
            std::printf(
                "{\"stoppedBeforeLevel\":%d,\"needMiB\":%.0f,\"availableMiB\":%.0f,\"estimateCpuMiB\":%.1f,"
                "\"estimateTransientMiB\":%.1f,\"estimateGpuMiB\":%.1f}\n",
                k, mib(retained + estimate.transientBytes), mib(available), mib(estimate.cpuBytes),
                mib(estimate.transientBytes), mib(estimate.gpuBytes));
            break;
        }
        const uint64_t allocatedBefore = mesh.allocatedBytes();
        const cumadh::platform::ProcessMemory before = *cumadh::platform::processMemory();
        const auto started = Clock::now();
        const cumadh::AddLevelResult result = mesh.addLevel();
        const double seconds = secondsSince(started);
        const cumadh::platform::ProcessMemory after = *cumadh::platform::processMemory();
        if (result.status != cumadh::AddLevelStatus::Added) {
            std::fprintf(stderr, "level %d failed: %s\n", k, result.error.c_str());
            return 1;
        }
        estimatedTotal += estimate.cpuBytes;
        shownBvh = estimate.bvhBytes;
        const int64_t used = difference(after.usedBytes, before.usedBytes);
        const int64_t peak = difference(after.peakBytes, before.usedBytes);
        std::printf("{\"level\":%d,\"vertices\":%zu,\"faces\":%zu,\"seconds\":%.2f,\"estimateCpuMiB\":%.1f,"
                    "\"estimateBvhMiB\":%.1f,\"estimateTransientMiB\":%.1f,\"estimateGpuMiB\":%.1f,"
                    "\"allocatedGrowthMiB\":%.1f,\"usedGrowthMiB\":%.1f,\"usedOverEstimate\":%.4f,"
                    "\"peakGrowthMiB\":%.1f,\"peakOverEstimatePlusTransient\":%.4f}\n",
                    k, mesh.active().positions.size(), mesh.active().faces.size(), seconds,
                    mib(estimate.cpuBytes), mib(estimate.bvhBytes), mib(estimate.transientBytes),
                    mib(estimate.gpuBytes), mib(mesh.allocatedBytes() - allocatedBefore), mib(used),
                    static_cast<double>(used) / static_cast<double>(retained), mib(peak),
                    static_cast<double>(peak) / static_cast<double>(retained + estimate.transientBytes));
        std::fflush(stdout);
    }

    const cumadh::platform::ProcessMemory end = *cumadh::platform::processMemory();
    const int64_t levelsUsed = difference(end.usedBytes, baseUsed);
    std::printf(
        "{\"levels\":%zu,\"estimatedLevelsMiB\":%.1f,\"usedByLevelsMiB\":%.1f,\"usedOverEstimate\":%.4f,"
        "\"processPeakMiB\":%.1f}\n",
        mesh.levelCount() - 1, mib(estimatedTotal + shownBvh), mib(levelsUsed),
        estimatedTotal == 0
            ? 0.0
            : static_cast<double>(levelsUsed) / static_cast<double>(estimatedTotal + shownBvh),
        mib(end.peakBytes));

    // Re-smoothing after a lower edit (ADR-009): move one level-1 vertex, then bring the
    // levels above up to date, first only where the edit reaches, then all of them.
    // updateThrough times the re-smoothing alone (showing the top would also build its
    // BVH).
    if (mesh.levelCount() > 2) {
        const std::size_t top = mesh.highestLevel();
        if (!mesh.setActiveLevel(1)) {
            return 1;
        }
        double seconds[2] = {0.0, 0.0};
        for (const bool partial : {true, false}) {
            mesh.setPartialResmoothing(partial);
            const uint32_t vertex = partial ? 0 : 1;
            const std::vector<uint32_t> vertices{vertex};
            const std::vector<cumadh::Vec3> positions{mesh.active().positions[vertex] * 1.1f};
            if (!mesh.setPositions(1, vertices, positions)) {
                return 1;
            }
            const auto started = Clock::now();
            std::string error;
            if (!mesh.updateThrough(top, &error)) {
                std::fprintf(stderr, "re-smoothing failed: %s\n", error.c_str());
                return 1;
            }
            seconds[partial ? 0 : 1] = secondsSince(started);
        }
        const cumadh::ResmoothStats& stats = mesh.resmoothStats();
        std::printf("{\"resmoothLevels2To%zuAfterALevel1Edit\":{\"partialSeconds\":%.4f,\"fullSeconds\":%.2f,"
                    "\"partialLevels\":%u,\"partialVertices\":%llu,\"topLevelVertices\":%zu}}\n",
                    top, seconds[0], seconds[1], stats.partialLevels,
                    static_cast<unsigned long long>(stats.partialVertices), mesh.level(top).positions.size());
    }
    return 0;
}
