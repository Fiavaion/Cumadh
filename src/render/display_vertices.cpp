#include "render/display_vertices.h"

#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/mesh/mesh.h"

#include <algorithm>
#include <bit>
#include <numeric>
#include <unordered_map>

namespace cumadh::render {
namespace {

// What makes a corner its own display vertex: its vertex, UV (bit for bit) and handedness.
struct CornerKey {
    uint32_t vertex = 0;
    uint32_t u = 0;
    uint32_t v = 0;
    bool mirrored = false;

    friend bool operator==(const CornerKey&, const CornerKey&) = default;
};

struct CornerKeyHash {
    std::size_t operator()(const CornerKey& key) const {
        uint64_t h = key.vertex;
        h = h * 0x9E3779B97F4A7C15ull ^ key.u;
        h = h * 0x9E3779B97F4A7C15ull ^ key.v;
        h = h * 0x9E3779B97F4A7C15ull ^ (key.mirrored ? 1u : 0u);
        return static_cast<std::size_t>(h ^ (h >> 29));
    }
};

Vec3 xyz(Vec4 v) { return {v.x, v.y, v.z}; }

} // namespace

DisplayVertices buildDisplayVertices(const Mesh& mesh, const LevelBvh* order,
                                     std::span<const Vec4> cornerTangents) {
    DisplayVertices result;
    result.baseCount = mesh.vertexCount();
    const auto slotOf = [order](uint32_t vertex) {
        return order != nullptr ? order->slotOf(vertex) : vertex;
    };
    const bool withUvs = mesh.uvs.size() == mesh.corners.size() && !mesh.uvs.empty();
    const bool withTangents = withUvs && cornerTangents.size() == mesh.corners.size();

    if (!withUvs) {
        for (const Face& face : mesh.faces) {
            for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
                result.triangles.push_back(slotOf(mesh.corners[face.firstCorner]));
                result.triangles.push_back(slotOf(mesh.corners[face.firstCorner + i]));
                result.triangles.push_back(slotOf(mesh.corners[face.firstCorner + i + 1]));
            }
        }
        return result;
    }

    const auto keyOf = [&](uint32_t corner) {
        const Vec2 uv = mesh.uvs[corner];
        const bool mirrored = withTangents && cornerTangents[corner].w < 0.0f;
        return CornerKey{mesh.corners[corner], std::bit_cast<uint32_t>(uv.x), std::bit_cast<uint32_t>(uv.y),
                         mirrored};
    };

    // Each vertex's first corner (face order) decides its slot's UV and handedness.
    constexpr uint32_t kNone = 0xFFFFFFFFu;
    std::vector<uint32_t> firstCorner(result.baseCount, kNone);
    for (const Face& face : mesh.faces) {
        for (uint32_t i = 0; i < face.cornerCount; ++i) {
            uint32_t& first = firstCorner[mesh.corners[face.firstCorner + i]];
            first = first == kNone ? face.firstCorner + i : first;
        }
    }

    // Display index of every corner: its slot, or a provisional extra (numbered in order
    // of appearance, baseCount + n), renumbered by source slot below.
    std::unordered_map<CornerKey, uint32_t, CornerKeyHash> extras;
    std::vector<uint32_t> provisionalSource;
    std::vector<Vec2> provisionalUv;
    std::vector<uint8_t> provisionalMirrored;
    std::vector<uint32_t> cornerDisplay(mesh.corners.size());
    for (uint32_t corner = 0; corner < mesh.corners.size(); ++corner) {
        const CornerKey key = keyOf(corner);
        if (key == keyOf(firstCorner[key.vertex])) {
            cornerDisplay[corner] = slotOf(key.vertex);
            continue;
        }
        const auto [it, added] = extras.try_emplace(key, static_cast<uint32_t>(provisionalSource.size()));
        if (added) {
            provisionalSource.push_back(slotOf(key.vertex));
            provisionalUv.push_back(mesh.uvs[corner]);
            provisionalMirrored.push_back(key.mirrored ? 1 : 0);
        }
        cornerDisplay[corner] = result.baseCount + it->second;
    }

    // Extras sorted by source slot (ties in order of appearance): rank of each.
    const std::size_t extraCount = provisionalSource.size();
    std::vector<uint32_t> byRank(extraCount);
    std::iota(byRank.begin(), byRank.end(), 0u);
    std::stable_sort(byRank.begin(), byRank.end(),
                     [&](uint32_t a, uint32_t b) { return provisionalSource[a] < provisionalSource[b]; });
    std::vector<uint32_t> rankOf(extraCount);
    result.extraSource.resize(extraCount);
    for (uint32_t rank = 0; rank < extraCount; ++rank) {
        rankOf[byRank[rank]] = rank;
        result.extraSource[rank] = provisionalSource[byRank[rank]];
    }
    for (uint32_t& display : cornerDisplay) {
        display =
            display < result.baseCount ? display : result.baseCount + rankOf[display - result.baseCount];
    }

    // UVs; tangents as the mean of their corners' (each corner's is a unit vector).
    const uint32_t total = result.count();
    result.uvs.assign(total, Vec2{});
    std::vector<Vec3> tangentSums(total);
    std::vector<uint8_t> mirrored(total, 0);
    if (order != nullptr) {
        const std::span<const uint32_t> slotVertex = order->slotVertex();
        for (uint32_t slot = 0; slot < result.baseCount; ++slot) {
            const uint32_t corner = firstCorner[slotVertex[slot]];
            result.uvs[slot] = corner != kNone ? mesh.uvs[corner] : Vec2{};
        }
    } else {
        for (uint32_t vertex = 0; vertex < result.baseCount; ++vertex) {
            result.uvs[vertex] = firstCorner[vertex] != kNone ? mesh.uvs[firstCorner[vertex]] : Vec2{};
        }
    }
    for (std::size_t e = 0; e < extraCount; ++e) {
        result.uvs[result.baseCount + rankOf[e]] = provisionalUv[e];
        mirrored[result.baseCount + rankOf[e]] = provisionalMirrored[e];
    }
    for (uint32_t corner = 0; corner < mesh.corners.size(); ++corner) {
        const uint32_t display = cornerDisplay[corner];
        if (withTangents) {
            tangentSums[display] += xyz(cornerTangents[corner]);
            mirrored[display] = cornerTangents[corner].w < 0.0f ? 1 : 0;
        }
    }
    result.tangents.resize(total);
    for (uint32_t d = 0; d < total; ++d) {
        Vec3 t = normalize(tangentSums[d]);
        if (length(t) == 0.0f) {
            t = {1.0f, 0.0f, 0.0f};
        }
        result.tangents[d] = {t.x, t.y, t.z, mirrored[d] != 0 ? -1.0f : 1.0f};
    }

    result.triangles.reserve(mesh.corners.size() * 3);
    for (const Face& face : mesh.faces) {
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            result.triangles.push_back(cornerDisplay[face.firstCorner]);
            result.triangles.push_back(cornerDisplay[face.firstCorner + i]);
            result.triangles.push_back(cornerDisplay[face.firstCorner + i + 1]);
        }
    }
    return result;
}

ExtraPatch extraPatch(std::span<const uint32_t> extraSource, const VertexPatch& patch) {
    ExtraPatch result;
    if (extraSource.empty()) {
        return result;
    }
    for (const VertexPatch::Range& range : patch.ranges) {
        const auto first = std::lower_bound(extraSource.begin(), extraSource.end(), range.firstSlot);
        const auto last = std::lower_bound(first, extraSource.end(), range.firstSlot + range.count);
        if (first == last) {
            continue;
        }
        ExtraPatch::Run run;
        run.firstExtra = static_cast<uint32_t>(first - extraSource.begin());
        run.count = static_cast<uint32_t>(last - first);
        run.offset = static_cast<uint32_t>(result.positions.size());
        for (auto it = first; it != last; ++it) {
            const std::size_t at = range.offset + (*it - range.firstSlot);
            result.positions.push_back(patch.positions[at]);
            result.normals.push_back(patch.normals[at]);
            result.freeze.push_back(at < patch.freeze.size() ? patch.freeze[at] : 0.0f);
        }
        result.runs.push_back(run);
    }
    return result;
}

} // namespace cumadh::render
