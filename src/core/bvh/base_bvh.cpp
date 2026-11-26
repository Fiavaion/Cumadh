#include "core/bvh/base_bvh.h"

#include "core/math/bounds.h"
#include "core/mesh/mesh.h"

#include <algorithm>
#include <exception>
#include <span>
#include <thread>
#include <utility>

namespace cumadh {
namespace {

// Below this many faces one thread orders the base; above, subtrees are ordered in
// parallel (each works on its own range of items, so the result does not depend on
// which thread does what).
constexpr uint32_t kParallelFaces = 1u << 16;
constexpr unsigned kMostThreads = 16;

// A face and its centroid, sorted together so the split reads memory in order.
struct Item {
    Vec3 centroid;
    uint32_t face = 0;
};

using Range = std::pair<uint32_t, uint32_t>;

// The axis along which the box is longest (x wins ties, then y).
int longestAxis(const Aabb& box) {
    const Vec3 size = box.size();
    int axis = 0;
    float longest = size.x;
    if (size.y > longest) {
        axis = 1;
        longest = size.y;
    }
    if (size.z > longest) {
        axis = 2;
    }
    return axis;
}

// Splits items [begin, end) at BaseBvh::splitPoint: the lower half gets the faces
// whose centroids come first along the longest axis (ties by face index).
void splitRange(std::vector<Item>& items, Range range) {
    const auto [begin, end] = range;
    Aabb box;
    for (uint32_t i = begin; i < end; ++i) {
        box.extend(items[i].centroid);
    }
    const auto first = items.begin() + begin;
    const auto nth = items.begin() + BaseBvh::splitPoint(begin, end);
    const auto last = items.begin() + end;
    switch (longestAxis(box)) {
    case 0:
        std::nth_element(first, nth, last, [](const Item& a, const Item& b) {
            return a.centroid.x < b.centroid.x || (a.centroid.x == b.centroid.x && a.face < b.face);
        });
        break;
    case 1:
        std::nth_element(first, nth, last, [](const Item& a, const Item& b) {
            return a.centroid.y < b.centroid.y || (a.centroid.y == b.centroid.y && a.face < b.face);
        });
        break;
    default:
        std::nth_element(first, nth, last, [](const Item& a, const Item& b) {
            return a.centroid.z < b.centroid.z || (a.centroid.z == b.centroid.z && a.face < b.face);
        });
        break;
    }
}

// Splits `range` and then its halves, all the way down (depth-first).
void orderSubtree(std::vector<Item>& items, Range range) {
    std::vector<Range> pending{range};
    while (!pending.empty()) {
        const auto [begin, end] = pending.back();
        pending.pop_back();
        if (end - begin < 2) {
            continue;
        }
        splitRange(items, {begin, end});
        const uint32_t split = BaseBvh::splitPoint(begin, end);
        pending.emplace_back(begin, split);
        pending.emplace_back(split, end);
    }
}

} // namespace

BaseBvh::BaseBvh(const Mesh& base, unsigned threadCount) {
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

    unsigned threads = threadCount;
    if (threads == 0) {
        threads =
            count < kParallelFaces ? 1u : std::clamp(std::thread::hardware_concurrency(), 1u, kMostThreads);
    }
    if (threads == 1) {
        orderSubtree(items, {0, count});
    } else {
        // The top of the tree level by level, until there are a few subtrees per thread;
        // then each thread orders whole subtrees.
        std::vector<Range> frontier{{0, count}};
        while (!frontier.empty() && frontier.size() < 2 * threads) {
            std::vector<Range> next;
            for (const Range& range : frontier) {
                if (range.second - range.first >= 2) {
                    splitRange(items, range);
                    const uint32_t split = splitPoint(range.first, range.second);
                    next.emplace_back(range.first, split);
                    next.emplace_back(split, range.second);
                }
            }
            frontier.swap(next);
        }
        // An exception (out of memory) must not leave a thread's function: it would end
        // the process. Each one is kept and the first rethrown after every thread joined.
        std::vector<std::exception_ptr> errors(threads);
        std::vector<std::thread> workers;
        for (unsigned t = 0; t < threads; ++t) {
            workers.emplace_back([&items, &frontier, &errors, t, threads] {
                try {
                    for (std::size_t i = t; i < frontier.size(); i += threads) {
                        orderSubtree(items, frontier[i]);
                    }
                } catch (...) {
                    errors[t] = std::current_exception();
                }
            });
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
        for (const std::exception_ptr& error : errors) {
            if (error) {
                std::rethrow_exception(error);
            }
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

} // namespace cumadh
