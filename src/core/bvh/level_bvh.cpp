#include "core/bvh/level_bvh.h"

#include "core/bvh/base_bvh.h"
#include "core/math/parallel_for.h"
#include "core/mesh/mesh.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <limits>
#include <memory>
#include <thread>
#include <utility>

namespace cumadh {
namespace {

constexpr uint32_t kNoIndex = LevelBvh::kNoIndex;

std::atomic<uint64_t> g_nextOrderId{1};

// Levels with at least this many faces are cut on several threads (at most
// kMostThreads); every thread works on its own share, and the results are combined in
// a fixed order, so the BVH is the same whatever the thread count.
constexpr uint32_t kParallelFaces = 1u << 16;
constexpr unsigned kMostThreads = 16;
// Refits of at least this many leaves run on several threads (a layer toggle; a dab
// refits a few dozen).
constexpr std::size_t kParallelLeaves = 256;

unsigned threadsFor(uint32_t faces) {
    return faces < kParallelFaces ? 1u : std::clamp(std::thread::hardware_concurrency(), 1u, kMostThreads);
}

// Runs work(chunk, begin, end) for `threads` consecutive chunks of [0, count), each on
// its own thread (inline for one).
template <typename Work>
void inChunks(uint32_t count, unsigned threads, const Work& work) {
    if (threads <= 1) {
        work(0u, 0u, count);
        return;
    }
    // As parallelFor: an exception (out of memory) is kept per thread and the first one
    // rethrown here after every thread joined, never left to end the process.
    std::vector<std::exception_ptr> errors(threads);
    std::vector<std::thread> workers;
    for (unsigned t = 0; t < threads; ++t) {
        const auto begin = static_cast<uint32_t>(uint64_t{count} * t / threads);
        const auto end = static_cast<uint32_t>(uint64_t{count} * (t + 1) / threads);
        workers.emplace_back([&work, &errors, t, begin, end] {
            try {
                work(t, begin, end);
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

// PBRT's gamma(3): the relative error bound of three rounded float operations. Growing
// a slab's far distance by 2 gamma(3) makes the ray-box test conservative, so a ray
// that touches a triangle on a box face is never lost to rounding (Pharr, Jakob,
// Humphreys, "Physically Based Rendering", 3rd ed., §3.9.2).
constexpr float kMachineEpsilon = std::numeric_limits<float>::epsilon() * 0.5f;
constexpr float kGamma3 = 3.0f * kMachineEpsilon / (1.0f - 3.0f * kMachineEpsilon);
constexpr float kFarGrowth = 1.0f + 2.0f * kGamma3;
// Boxes entered this little beyond the best hit are still searched, so an equally near
// hit on a lower face (a ray through a shared edge) is not skipped by rounding.
constexpr float kTieSlack = 1.0f + 1e-6f;

float axisOf(Vec3 p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

// Where the ray enters `box` (clamped to 0), if it does before `limit`.
bool enterBox(const Aabb& box, const Ray& ray, Vec3 inverse, float limit, float& enter) {
    float tNear = 0.0f;
    float tFar = limit;
    for (int axis = 0; axis < 3; ++axis) {
        const float origin = axisOf(ray.origin, axis);
        const float lo = axisOf(box.min, axis);
        const float hi = axisOf(box.max, axis);
        if (axisOf(ray.direction, axis) == 0.0f) {
            if (origin < lo || origin > hi) {
                return false;
            }
            continue;
        }
        const float inv = axisOf(inverse, axis);
        float t0 = (lo - origin) * inv;
        float t1 = (hi - origin) * inv;
        if (t0 > t1) {
            std::swap(t0, t1);
        }
        t1 *= kFarGrowth;
        tNear = std::max(tNear, t0);
        tFar = std::min(tFar, t1);
        if (tNear > tFar) {
            return false;
        }
    }
    enter = tNear;
    return true;
}

// Squared distance from `p` to the box (0 inside), summed in the same order as dot(),
// so it never exceeds the squared distance to a point inside the box.
float squaredDistance(const Aabb& box, Vec3 p) {
    const auto gap = [](float lo, float hi, float x) { return x < lo ? lo - x : x > hi ? x - hi : 0.0f; };
    const float dx = gap(box.min.x, box.max.x, p.x);
    const float dy = gap(box.min.y, box.max.y, p.y);
    const float dz = gap(box.min.z, box.max.z, p.z);
    return dx * dx + dy * dy + dz * dz;
}

// The best hit so far, with the tie-break of LevelBvh::raycast.
struct Nearest {
    float distance = std::numeric_limits<float>::infinity();
    uint32_t face = kNoIndex;
    uint32_t fan = 0; // which fan triangle of the face
    float u = 0.0f;
    float v = 0.0f;
    std::array<uint32_t, 3> triangle{};

    bool beats(float t, uint32_t f, uint32_t i) const {
        return t < distance || (t == distance && (f < face || (f == face && i < fan)));
    }
};

} // namespace

uint32_t LevelBvh::cellFaces(uint32_t runFaces, std::size_t levelIndex, uint32_t maxLeafFaces) {
    if (runFaces <= maxLeafFaces || levelIndex == 0) {
        return runFaces;
    }
    // The largest power of 4 not above maxLeafFaces, and not above the descendants of
    // one level-1 face (4^(k-1)), so that it divides the run (cornerCount x 4^(k-1)).
    uint64_t faces = 1;
    while (faces * 4 <= maxLeafFaces && faces * 4 <= (uint64_t{1} << (2 * (levelIndex - 1)))) {
        faces *= 4;
    }
    return static_cast<uint32_t>(faces);
}

uint64_t LevelBvh::cellCount(const Mesh& baseMesh, std::size_t levelIndex, uint32_t maxLeafFaces) {
    if (levelIndex == 0) {
        return baseMesh.faceCount();
    }
    const unsigned shift = static_cast<unsigned>(2 * (levelIndex - 1));
    uint64_t cells = 0;
    for (const Face& face : baseMesh.faces) {
        const auto run = static_cast<uint32_t>(uint64_t{face.cornerCount} << shift);
        cells += run / cellFaces(run, levelIndex, std::max(maxLeafFaces, 1u));
    }
    return cells;
}

std::shared_ptr<LevelBvh> LevelBvh::build(std::shared_ptr<const BaseBvh> base, const Mesh& baseMesh,
                                          const Mesh& level, std::size_t levelIndex, uint32_t maxLeafFaces,
                                          unsigned threadCount) {
    const uint32_t baseFaces = base->faceCount();
    if (baseFaces != baseMesh.faceCount()) {
        return nullptr;
    }
    maxLeafFaces = std::max(maxLeafFaces, 1u);
    std::shared_ptr<LevelBvh> bvh(new LevelBvh());
    bvh->m_base = base;
    bvh->m_levelIndex = levelIndex;
    bvh->m_orderId = g_nextOrderId.fetch_add(1);

    // Each base face's faces at this level (the header's formula), checked against the
    // level's own face count, and cut into cells.
    const unsigned shift = levelIndex == 0 ? 0u : static_cast<unsigned>(2 * (levelIndex - 1));
    std::vector<uint32_t> cellStart(uint64_t{baseFaces} + 1, 0); // per rank, its first cell
    uint64_t total = 0;
    for (uint32_t rank = 0; rank < baseFaces; ++rank) {
        const Face& face = baseMesh.faces[base->faceOfRank(rank)];
        const uint64_t first = levelIndex == 0 ? base->faceOfRank(rank) : uint64_t{face.firstCorner} << shift;
        const uint64_t count = levelIndex == 0 ? 1 : uint64_t{face.cornerCount} << shift;
        if (first + count > level.faceCount()) {
            return nullptr;
        }
        const uint32_t perCell = cellFaces(static_cast<uint32_t>(count), levelIndex, maxLeafFaces);
        for (uint64_t cell = first; cell < first + count; cell += perCell) {
            bvh->m_runs.push_back({static_cast<uint32_t>(cell), perCell});
            bvh->m_cellRank.push_back(rank);
        }
        cellStart[rank + 1] = static_cast<uint32_t>(bvh->m_runs.size());
        total += count;
    }
    if (total != level.faceCount()) {
        return nullptr;
    }
    for (const Face& face : level.faces) {
        if (uint64_t{face.firstCorner} + face.cornerCount > level.corners.size()) {
            return nullptr;
        }
    }
    for (const uint32_t vertex : level.corners) {
        if (vertex >= level.vertexCount()) {
            return nullptr;
        }
    }
    const auto cells = static_cast<uint32_t>(bvh->m_runs.size());

    // Owners: the lowest cell among the cells using each vertex (a minimum, so the
    // threads may meet vertices in any order and the result is the same). The minimum is
    // taken in std::atomic storage, not through std::atomic_ref on the plain vector,
    // which libc++ before 19 (Xcode 16's and clang 18's) does not provide; joining the
    // threads orders the atomic writes before the copy out.
    const uint32_t vertexCount = level.vertexCount();
    const unsigned threads = threadCount != 0 ? threadCount : threadsFor(level.faceCount());
    std::vector<uint32_t>& owner = bvh->m_vertexOwner;
    {
        const std::unique_ptr<std::atomic<uint32_t>[]> lowest(new std::atomic<uint32_t>[vertexCount]);
        for (uint32_t v = 0; v < vertexCount; ++v) {
            lowest[v].store(kNoIndex, std::memory_order_relaxed);
        }
        inChunks(cells, threads, [&](unsigned, uint32_t cellBegin, uint32_t cellEnd) {
            for (uint32_t cell = cellBegin; cell < cellEnd; ++cell) {
                const FaceRun run = bvh->m_runs[cell];
                for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                    for (const uint32_t v : level.faceVertices(f)) {
                        std::atomic<uint32_t>& slot = lowest[v];
                        uint32_t current = slot.load(std::memory_order_relaxed);
                        while (cell < current &&
                               !slot.compare_exchange_weak(current, cell, std::memory_order_relaxed)) {
                        }
                    }
                }
            }
        });
        owner.resize(vertexCount);
        for (uint32_t v = 0; v < vertexCount; ++v) {
            owner[v] = lowest[v].load(std::memory_order_relaxed);
        }
    }
    std::vector<uint32_t> slotStart(uint64_t{cells} + 2, 0); // per cell, then the unowned
    for (const uint32_t cell : owner) {
        if (cell != kNoIndex) {
            ++slotStart[cell + 1];
        }
    }
    uint32_t owned = 0;
    for (uint32_t cell = 0; cell < cells; ++cell) {
        owned += slotStart[cell + 1];
        slotStart[cell + 1] = owned;
    }
    bvh->m_ownedSlots = owned;
    slotStart[cells + 1] = vertexCount;

    // Slots: a counting sort by owner cell, stable in vertex index.
    bvh->m_slotVertex.resize(vertexCount);
    bvh->m_vertexSlot.resize(vertexCount);
    {
        std::vector<uint32_t> next(slotStart.begin(), slotStart.begin() + cells + 1);
        next[cells] = owned; // unowned vertices go last
        for (uint32_t v = 0; v < vertexCount; ++v) {
            const uint32_t slot = next[owner[v] == kNoIndex ? cells : owner[v]]++;
            bvh->m_slotVertex[slot] = v;
            bvh->m_vertexSlot[v] = slot;
        }
    }

    // The cut: depth-first down the base tree, then down the cells of one base face,
    // until a node is small enough.
    std::vector<uint64_t> facesBefore(uint64_t{cells} + 1, 0); // per cell, prefix sums
    for (uint32_t cell = 0; cell < cells; ++cell) {
        facesBefore[cell + 1] = facesBefore[cell] + bvh->m_runs[cell].count;
    }
    struct Pending {
        uint32_t begin;
        uint32_t end;
        uint32_t parent;
        bool isRight;
    };
    std::vector<Pending> pending;
    if (cells > 0) {
        pending.push_back({0, cells, kNoIndex, false});
    }
    bvh->m_leafOfCell.assign(cells, kNoIndex);
    while (!pending.empty()) {
        const Pending item = pending.back();
        pending.pop_back();
        const auto index = static_cast<uint32_t>(bvh->m_nodes.size());
        Node node;
        node.cellBegin = item.begin;
        node.cellEnd = item.end;
        node.parent = item.parent;
        if (item.isRight) {
            bvh->m_nodes[item.parent].right = index;
        }
        const bool isLeaf =
            item.end - item.begin == 1 || facesBefore[item.end] - facesBefore[item.begin] <= maxLeafFaces;
        if (isLeaf) {
            node.leaf = static_cast<uint32_t>(bvh->m_leaves.size());
            bvh->m_leaves.push_back(
                {index, item.begin, item.end, slotStart[item.begin], slotStart[item.end]});
            for (uint32_t cell = item.begin; cell < item.end; ++cell) {
                bvh->m_leafOfCell[cell] = node.leaf;
            }
        } else {
            // Several base faces: the base tree's split (such a node always starts and
            // ends on a base face's cells). One base face: its cells in half.
            const uint32_t firstRank = bvh->m_cellRank[item.begin];
            const uint32_t lastRank = bvh->m_cellRank[item.end - 1];
            const uint32_t split = firstRank != lastRank
                                       ? cellStart[BaseBvh::splitPoint(firstRank, lastRank + 1)]
                                       : item.begin + (item.end - item.begin) / 2;
            pending.push_back({split, item.end, index, true});    // visited second
            pending.push_back({item.begin, split, index, false}); // visited next: index + 1
        }
        bvh->m_nodes.push_back(node);
    }

    // Leaf boxes and neighbours, from the leaves' faces; each thread takes a run of
    // leaves and collects its own neighbour pairs.
    const auto leafCount = static_cast<uint32_t>(bvh->m_leaves.size());
    const unsigned leafThreads = std::min<unsigned>(threads, std::max(1u, leafCount));
    std::vector<std::vector<uint64_t>> pairsOf(leafThreads);
    inChunks(leafCount, leafThreads, [&](unsigned chunk, uint32_t leafBegin, uint32_t leafEnd) {
        std::vector<uint64_t>& pairs = pairsOf[chunk];
        std::vector<uint64_t> leafPairs;
        std::vector<uint32_t> users; // the leaves one face involves: its own and its vertices' owners
        for (uint32_t l = leafBegin; l < leafEnd; ++l) {
            const Leaf& leaf = bvh->m_leaves[l];
            bvh->m_nodes[leaf.node].bounds = bvh->leafBounds(level, leaf);
            leafPairs.clear();
            for (uint32_t cell = leaf.cellBegin; cell < leaf.cellEnd; ++cell) {
                const FaceRun run = bvh->m_runs[cell];
                for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                    users.assign(1, l);
                    for (const uint32_t v : level.faceVertices(f)) {
                        const uint32_t o = owner[v];
                        const uint32_t user =
                            o >= leaf.cellBegin && o < leaf.cellEnd ? l : bvh->m_leafOfCell[o];
                        if (std::find(users.begin(), users.end(), user) == users.end()) {
                            users.push_back(user);
                        }
                    }
                    for (const uint32_t a : users) {
                        for (const uint32_t b : users) {
                            if (a != b) {
                                leafPairs.push_back(uint64_t{a} << 32 | b);
                            }
                        }
                    }
                }
            }
            std::sort(leafPairs.begin(), leafPairs.end());
            leafPairs.erase(std::unique(leafPairs.begin(), leafPairs.end()), leafPairs.end());
            pairs.insert(pairs.end(), leafPairs.begin(), leafPairs.end());
        }
    });
    std::vector<uint64_t> pairs;
    for (const std::vector<uint64_t>& chunk : pairsOf) {
        pairs.insert(pairs.end(), chunk.begin(), chunk.end());
    }
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
    bvh->m_neighbourStarts.assign(bvh->m_leaves.size() + 1, 0);
    bvh->m_neighbours.resize(pairs.size());
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        ++bvh->m_neighbourStarts[(pairs[i] >> 32) + 1];
        bvh->m_neighbours[i] = static_cast<uint32_t>(pairs[i] & 0xffffffffu);
    }
    for (std::size_t l = 0; l < bvh->m_leaves.size(); ++l) {
        bvh->m_neighbourStarts[l + 1] += bvh->m_neighbourStarts[l];
    }

    // Inner boxes: children come after their parent, so go backwards.
    for (std::size_t i = bvh->m_nodes.size(); i-- > 0;) {
        Node& node = bvh->m_nodes[i];
        if (node.leaf == kNoIndex) {
            node.bounds = bvh->m_nodes[i + 1].bounds;
            const Aabb& right = bvh->m_nodes[node.right].bounds;
            node.bounds.extend(right.min);
            node.bounds.extend(right.max);
        }
    }
    bvh->m_dirty.assign(bvh->m_leaves.size(), 0);
    return bvh;
}

uint32_t LevelBvh::ownerFace(uint32_t vertex) const {
    const uint32_t cell = m_vertexOwner[vertex];
    return cell == kNoIndex ? kNoIndex : m_base->faceOfRank(m_cellRank[cell]);
}

uint32_t LevelBvh::leafOfVertex(uint32_t vertex) const {
    const uint32_t cell = m_vertexOwner[vertex];
    return cell == kNoIndex ? kNoIndex : m_leafOfCell[cell];
}

uint32_t LevelBvh::baseFaceOfRank(uint32_t rank) const { return m_base->faceOfRank(rank); }

std::span<const uint32_t> LevelBvh::neighbours(uint32_t leaf) const {
    return {m_neighbours.data() + m_neighbourStarts[leaf], m_neighbours.data() + m_neighbourStarts[leaf + 1]};
}

Aabb LevelBvh::leafBounds(const Mesh& level, const Leaf& leaf) const {
    Aabb box;
    for (uint32_t cell = leaf.cellBegin; cell < leaf.cellEnd; ++cell) {
        const FaceRun run = m_runs[cell];
        for (uint32_t f = run.first; f < run.first + run.count; ++f) {
            for (const uint32_t v : level.faceVertices(f)) {
                box.extend(level.positions[v]);
            }
        }
    }
    return box;
}

std::optional<RayHit> LevelBvh::raycast(const Mesh& level, const Ray& ray) const {
    if (m_nodes.empty()) {
        return std::nullopt;
    }
    const Vec3 inverse{ray.direction.x != 0.0f ? 1.0f / ray.direction.x : 0.0f,
                       ray.direction.y != 0.0f ? 1.0f / ray.direction.y : 0.0f,
                       ray.direction.z != 0.0f ? 1.0f / ray.direction.z : 0.0f};
    Nearest best;
    const auto limit = [&best] { return best.distance * kTieSlack; };

    struct Visit {
        uint32_t node;
        float enter;
    };
    std::vector<Visit> stack;
    float enter = 0.0f;
    if (enterBox(m_nodes[0].bounds, ray, inverse, limit(), enter)) {
        stack.push_back({0, enter});
    }
    while (!stack.empty()) {
        const Visit visit = stack.back();
        stack.pop_back();
        if (visit.enter > limit()) {
            continue;
        }
        const Node& node = m_nodes[visit.node];
        if (node.leaf != kNoIndex) {
            for (uint32_t cell = node.cellBegin; cell < node.cellEnd; ++cell) {
                const FaceRun run = m_runs[cell];
                for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                    const std::span<const uint32_t> v = level.faceVertices(f);
                    for (uint32_t i = 1; i + 1 < v.size(); ++i) { // fan from corner 0
                        const TriangleHit hit = intersectTriangle(
                            ray, level.positions[v[0]], level.positions[v[i]], level.positions[v[i + 1]]);
                        if (hit.distance > 0.0f && best.beats(hit.distance, f, i)) {
                            best = {hit.distance, f, i, hit.u, hit.v, {v[0], v[i], v[i + 1]}};
                        }
                    }
                }
            }
            continue;
        }
        // Children: the nearer is searched first (pushed last).
        const uint32_t children[2] = {visit.node + 1, node.right};
        float enters[2] = {0.0f, 0.0f};
        bool hits[2];
        for (int c = 0; c < 2; ++c) {
            hits[c] = enterBox(m_nodes[children[c]].bounds, ray, inverse, limit(), enters[c]);
        }
        const int first = hits[0] && hits[1] && enters[1] < enters[0] ? 1 : 0;
        for (const int c : {1 - first, first}) {
            if (hits[c]) {
                stack.push_back({children[c], enters[c]});
            }
        }
    }
    if (best.face == kNoIndex) {
        return std::nullopt;
    }
    RayHit hit;
    hit.distance = best.distance;
    hit.point = ray.origin + ray.direction * best.distance;
    hit.face = best.face;
    hit.triangle = best.triangle;
    hit.barycentric = {1.0f - best.u - best.v, best.u, best.v};
    return hit;
}

void LevelBvh::gather(const Mesh& level, Vec3 centre, float radius, std::vector<GatherHit>& hits) const {
    if (m_nodes.empty() || !(radius >= 0.0f)) {
        return;
    }
    const float squaredRadius = radius * radius;
    std::vector<uint32_t> stack{0};
    while (!stack.empty()) {
        const uint32_t index = stack.back();
        stack.pop_back();
        const Node& node = m_nodes[index];
        if (squaredDistance(node.bounds, centre) > squaredRadius) {
            continue;
        }
        if (node.leaf == kNoIndex) {
            stack.push_back(node.right);
            stack.push_back(index + 1); // the first child is searched first
            continue;
        }
        const Leaf& leaf = m_leaves[node.leaf];
        for (uint32_t slot = leaf.slotBegin; slot < leaf.slotEnd; ++slot) {
            const uint32_t v = m_slotVertex[slot];
            const Vec3 d = level.positions[v] - centre;
            const float squared = dot(d, d);
            if (squared <= squaredRadius) {
                hits.push_back({v, std::sqrt(squared)});
            }
        }
    }
}

std::vector<uint32_t> LevelBvh::leavesOwning(std::span<const uint32_t> vertices) const {
    // A flag per leaf, not a sorted list per vertex: a layer toggle moves a million
    // vertices of a thousand leaves (ADR-013), five million for a whole-level layer
    // (M3 review F3). A large set is flagged by kMostParallelThreads chunks of vertices,
    // each into its own flags (no two threads write one byte), then OR-ed together.
    constexpr std::size_t kParallelVertices = 1u << 18;
    std::vector<uint8_t> owns(m_leaves.size(), 0);
    const auto flag = [this, vertices](std::size_t begin, std::size_t end, std::vector<uint8_t>& into) {
        for (std::size_t i = begin; i < end; ++i) {
            const uint32_t leaf = leafOfVertex(vertices[i]);
            if (leaf != kNoIndex) {
                into[leaf] = 1;
            }
        }
    };
    if (vertices.size() < kParallelVertices) {
        flag(0, vertices.size(), owns);
    } else {
        const std::size_t chunks = kMostParallelThreads;
        const std::size_t perChunk = (vertices.size() + chunks - 1) / chunks;
        std::vector<std::vector<uint8_t>> partial(chunks, std::vector<uint8_t>(m_leaves.size(), 0));
        parallelFor(chunks, 1, [&](std::size_t begin, std::size_t end) {
            for (std::size_t chunk = begin; chunk < end; ++chunk) {
                flag(std::min(vertices.size(), chunk * perChunk),
                     std::min(vertices.size(), (chunk + 1) * perChunk), partial[chunk]);
            }
        });
        for (const std::vector<uint8_t>& flags : partial) {
            for (std::size_t leaf = 0; leaf < owns.size(); ++leaf) {
                owns[leaf] |= flags[leaf];
            }
        }
    }
    std::vector<uint32_t> leaves;
    for (uint32_t leaf = 0; leaf < owns.size(); ++leaf) {
        if (owns[leaf] != 0) {
            leaves.push_back(leaf);
        }
    }
    return leaves;
}

void LevelBvh::verticesMoved(const Mesh& level, std::span<const uint32_t> vertices) {
    const std::vector<uint32_t> owners = leavesOwning(vertices);
    std::vector<uint32_t> refit = owners;
    for (const uint32_t leaf : owners) {
        markDirty(leaf);
        const std::span<const uint32_t> around = neighbours(leaf);
        refit.insert(refit.end(), around.begin(), around.end());
    }
    std::sort(refit.begin(), refit.end());
    refit.erase(std::unique(refit.begin(), refit.end()), refit.end());
    refitLeaves(level, refit);
}

void LevelBvh::markDirty(uint32_t leaf) { m_dirty[leaf] = 1; }

std::vector<uint32_t> LevelBvh::takeDirtyLeaves() {
    std::vector<uint32_t> dirty;
    for (uint32_t leaf = 0; leaf < m_dirty.size(); ++leaf) {
        if (m_dirty[leaf] != 0) {
            dirty.push_back(leaf);
            m_dirty[leaf] = 0;
        }
    }
    return dirty;
}

void LevelBvh::refitAncestors(uint32_t node) {
    for (uint32_t parent = m_nodes[node].parent; parent != kNoIndex; parent = m_nodes[parent].parent) {
        Node& inner = m_nodes[parent];
        inner.bounds = m_nodes[parent + 1].bounds;
        const Aabb& right = m_nodes[inner.right].bounds;
        inner.bounds.extend(right.min);
        inner.bounds.extend(right.max);
    }
}

void LevelBvh::refitLeaves(const Mesh& level, std::span<const uint32_t> leaves) {
    // Each leaf's box is its own node's: independent, so large refits run in parallel.
    parallelFor(leaves.size(), kParallelLeaves, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            m_nodes[m_leaves[leaves[i]].node].bounds = leafBounds(level, m_leaves[leaves[i]]);
        }
    });
    for (const uint32_t leaf : leaves) {
        refitAncestors(m_leaves[leaf].node);
    }
}

void LevelBvh::refitAll(const Mesh& level) {
    for (const Leaf& leaf : m_leaves) {
        m_nodes[leaf.node].bounds = leafBounds(level, leaf);
    }
    for (std::size_t i = m_nodes.size(); i-- > 0;) {
        Node& node = m_nodes[i];
        if (node.leaf == kNoIndex) {
            node.bounds = m_nodes[i + 1].bounds;
            const Aabb& right = m_nodes[node.right].bounds;
            node.bounds.extend(right.min);
            node.bounds.extend(right.max);
        }
    }
}

uint64_t LevelBvh::allocatedBytes() const {
    const auto bytes = [](const auto& values) {
        return static_cast<uint64_t>(values.capacity()) * sizeof(values[0]);
    };
    return bytes(m_runs) + bytes(m_cellRank) + bytes(m_vertexOwner) + bytes(m_vertexSlot) +
           bytes(m_slotVertex) + bytes(m_nodes) + bytes(m_leaves) + bytes(m_leafOfCell) +
           bytes(m_neighbourStarts) + bytes(m_neighbours) + bytes(m_dirty);
}

} // namespace cumadh
