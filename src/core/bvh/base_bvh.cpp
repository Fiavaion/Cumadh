#include "core/bvh/base_bvh.h"

#include "core/math/bounds.h"
#include "core/mesh/mesh.h"

#include <algorithm>
#include <span>
#include <utility>

namespace cre {
namespace {

// A face and its centroid, sorted together so the split reads memory in order.
struct Item {
    Vec3 centroid;
    uint32_t face = 0;
};

float coordinate(Vec3 p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

// The axis along which the box is longest (x wins ties, then y).
int longestAxis(const Aabb& box) {
    const Vec3 size = box.size();
    int axis = 0;
    if (size.y > size.x) {
        axis = 1;
    }
    if (size.z > coordinate(size, axis)) {
        axis = 2;
    }
    return axis;
}

} // namespace

BaseBvh::BaseBvh(const Mesh& base) {
    const uint32_t count = base.faceCount();
    std::vector<Item> items(count);
    for (uint32_t f = 0; f < count; ++f) {
        const std::span<const uint32_t> corners = base.faceVertices(f);
        Vec3 sum;
        for (const uint32_t v : corners) {
            sum += base.positions[v];
        }
        items[f] = {corners.empty() ? Vec3{} : sum / static_cast<float>(corners.size()), f};
    }

    // Depth-first over the implicit tree; each range is split in place.
    std::vector<std::pair<uint32_t, uint32_t>> pending;
    if (count >= 2) {
        pending.emplace_back(0, count);
    }
    while (!pending.empty()) {
        const auto [begin, end] = pending.back();
        pending.pop_back();
        Aabb box;
        for (uint32_t i = begin; i < end; ++i) {
            box.extend(items[i].centroid);
        }
        const int axis = longestAxis(box);
        const uint32_t split = splitPoint(begin, end);
        std::nth_element(items.begin() + begin, items.begin() + split, items.begin() + end,
                         [axis](const Item& a, const Item& b) {
                             const float ca = coordinate(a.centroid, axis);
                             const float cb = coordinate(b.centroid, axis);
                             return ca < cb || (ca == cb && a.face < b.face);
                         });
        if (split - begin >= 2) {
            pending.emplace_back(begin, split);
        }
        if (end - split >= 2) {
            pending.emplace_back(split, end);
        }
    }

    m_faceOfRank.resize(count);
    m_rankOfFace.resize(count);
    for (uint32_t rank = 0; rank < count; ++rank) {
        m_faceOfRank[rank] = items[rank].face;
        m_rankOfFace[items[rank].face] = rank;
    }
}

uint64_t BaseBvh::allocatedBytes() const {
    return (m_faceOfRank.capacity() + m_rankOfFace.capacity()) * sizeof(uint32_t);
}

} // namespace cre
