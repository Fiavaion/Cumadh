#include "core/bvh/vertex_patch.h"

#include "core/bvh/level_bvh.h"
#include "core/math/parallel_for.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"

#include <algorithm>

namespace cumadh {
namespace {

constexpr uint32_t kNoIndex = LevelBvh::kNoIndex;
// Patches of at least this many leaves are built on several threads (a layer toggle; a
// dab's patch carries a few dozen leaves).
constexpr std::size_t kParallelLeaves = 64;

// `leaves` and all their neighbours, each once, ascending.
std::vector<uint32_t> withNeighbours(const LevelBvh& bvh, std::span<const uint32_t> leaves) {
    std::vector<uint32_t> result(leaves.begin(), leaves.end());
    for (const uint32_t leaf : leaves) {
        const std::span<const uint32_t> around = bvh.neighbours(leaf);
        result.insert(result.end(), around.begin(), around.end());
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

} // namespace

VertexPatch makeVertexPatch(const Mesh& level, const LevelBvh& bvh, std::span<const uint32_t> movedLeaves) {
    VertexPatch patch;
    patch.orderId = bvh.orderId();
    const std::vector<uint32_t> carried = withNeighbours(bvh, movedLeaves);

    // Where each carried leaf's data goes.
    std::vector<uint32_t> offsetOfLeaf(bvh.leaves().size(), kNoIndex);
    uint32_t total = 0;
    for (const uint32_t leaf : carried) {
        const LevelBvh::Leaf& info = bvh.leaves()[leaf];
        const uint32_t count = info.slotEnd - info.slotBegin;
        patch.ranges.push_back({leaf, info.slotBegin, count, total});
        offsetOfLeaf[leaf] = total;
        total += count;
    }
    // The three arrays side by side for a large patch: zeroing 140 MB of fresh pages for
    // a whole-level layer's toggle took 40-50 ms on one thread (M3 review F3).
    constexpr std::size_t kParallelAllocation = 1u << 18;
    parallelFor(3, total >= kParallelAllocation ? 1 : 4, [&](std::size_t begin, std::size_t end) {
        for (std::size_t array = begin; array < end; ++array) {
            switch (array) {
            case 0: patch.positions.resize(total); break;
            case 1: patch.normals.assign(total, Vec3{}); break;
            default: patch.freeze.resize(total); break;
            }
        }
    });
    const std::span<const uint32_t> slotVertex = bvh.slotVertex();

    // The carried leaves split into contiguous groups, one per thread for a large patch (a
    // layer toggle, ADR-013), one for a dab's. A group sums the normals of its own
    // vertices from the faces of its leaves' neighbourhood, in ascending face order, which
    // holds every face around those vertices (level_bvh.h "Neighbours"): each vertex gets
    // the sum a full upload computes, in the same order, whatever the grouping.
    parallelFor(patch.ranges.size(), kParallelLeaves, [&](std::size_t begin, std::size_t end) {
        std::vector<uint32_t> group;
        for (std::size_t r = begin; r < end; ++r) {
            const VertexPatch::Range& range = patch.ranges[r];
            group.push_back(range.leaf);
            for (uint32_t i = 0; i < range.count; ++i) {
                const uint32_t v = slotVertex[range.firstSlot + i];
                patch.positions[range.offset + i] = level.positions[v];
                patch.freeze[range.offset + i] = freezeAt(level, v);
            }
        }
        const uint32_t firstLeaf = group.front();
        const uint32_t lastLeaf = group.back();
        std::vector<FaceRun> runs;
        for (const uint32_t leaf : withNeighbours(bvh, group)) {
            const LevelBvh::Leaf& info = bvh.leaves()[leaf];
            for (uint32_t cell = info.cellBegin; cell < info.cellEnd; ++cell) {
                runs.push_back(bvh.faceRun(cell));
            }
        }
        std::sort(runs.begin(), runs.end(),
                  [](const FaceRun& a, const FaceRun& b) { return a.first < b.first; });
        // Per corner of the current face: where its normal goes (kNoIndex: not carried).
        std::vector<uint32_t> targets;
        for (const FaceRun& run : runs) {
            for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                const std::span<const uint32_t> corners = level.faceVertices(f);
                targets.clear();
                bool any = false;
                for (const uint32_t v : corners) {
                    const uint32_t leaf = bvh.leafOfVertex(v);
                    // Carried leaves are ascending, so the group's are those in [first, last].
                    if (leaf != kNoIndex && leaf >= firstLeaf && leaf <= lastLeaf &&
                        offsetOfLeaf[leaf] != kNoIndex) {
                        targets.push_back(offsetOfLeaf[leaf] +
                                          (bvh.slotOf(v) - bvh.leaves()[leaf].slotBegin));
                        any = true;
                    } else {
                        targets.push_back(kNoIndex);
                    }
                }
                if (!any) {
                    continue;
                }
                // As computeVertexNormals: the face's unit normal times its angle there.
                const Vec3 unit = normalize(polygonNormalTimesTwoArea(level, f));
                for (std::size_t corner = 0; corner < targets.size(); ++corner) {
                    if (targets[corner] != kNoIndex) {
                        patch.normals[targets[corner]] +=
                            unit * cornerAngle(level, level.positions, f, corner);
                    }
                }
            }
        }
        for (std::size_t r = begin; r < end; ++r) {
            const VertexPatch::Range& range = patch.ranges[r];
            for (uint32_t i = 0; i < range.count; ++i) {
                patch.normals[range.offset + i] = normalize(patch.normals[range.offset + i]);
            }
        }
    });
    return patch;
}

VertexPatch mergeVertexPatches(std::span<const VertexPatch* const> patches) {
    VertexPatch merged;
    if (patches.empty()) {
        return merged;
    }
    merged.orderId = patches.back()->orderId;
    // Newest first: the first patch to carry a leaf wins.
    struct Source {
        const VertexPatch* patch;
        const VertexPatch::Range* range;
    };
    std::vector<Source> sources;
    for (std::size_t p = patches.size(); p-- > 0;) {
        if (patches[p]->orderId != merged.orderId) {
            continue;
        }
        for (const VertexPatch::Range& range : patches[p]->ranges) {
            sources.push_back({patches[p], &range});
        }
    }
    std::stable_sort(sources.begin(), sources.end(),
                     [](const Source& a, const Source& b) { return a.range->leaf < b.range->leaf; });
    sources.erase(
        std::unique(sources.begin(), sources.end(),
                    [](const Source& a, const Source& b) { return a.range->leaf == b.range->leaf; }),
        sources.end());
    for (const Source& source : sources) {
        const VertexPatch::Range& range = *source.range;
        merged.ranges.push_back(
            {range.leaf, range.firstSlot, range.count, static_cast<uint32_t>(merged.positions.size())});
        const auto from = static_cast<std::ptrdiff_t>(range.offset);
        const auto to = from + static_cast<std::ptrdiff_t>(range.count);
        merged.positions.insert(merged.positions.end(), source.patch->positions.begin() + from,
                                source.patch->positions.begin() + to);
        merged.normals.insert(merged.normals.end(), source.patch->normals.begin() + from,
                              source.patch->normals.begin() + to);
        merged.freeze.insert(merged.freeze.end(), source.patch->freeze.begin() + from,
                             source.patch->freeze.begin() + to);
    }
    return merged;
}

} // namespace cumadh
