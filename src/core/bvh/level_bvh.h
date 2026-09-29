#pragma once

// A subdivision level's bounding-volume hierarchy, its vertex numbering for the GPU and
// its dirty flags (ARCHITECTURE §2.2 `Level::bvh`, `Level::dirty`; §3 `bvh.raycast`,
// `bvh.gather`; §6 per-node vertex ranges; ADR-009).
//
// Layout. The hierarchy is the base mesh's (base_bvh.h), cut per level: going down from
// the root, a node becomes a leaf of this level once its base faces have at most
// `maxLeafFaces` faces at this level, or it is a single base face. So one tree serves
// every level, with small leaves near the base and one base face per leaf at dense
// levels. Every node, leaf or not, is a contiguous range of base-face ranks.
//
// Faces. Catmull-Clark numbers the children of face f consecutively (subdivision.h),
// so at level k >= 1 the descendants of base face f are the consecutive faces
// [4^(k-1) * f.firstCorner, 4^(k-1) * (f.firstCorner + f.cornerCount)) (one quad per
// corner at level 1, then four per quad). A leaf's faces are those runs, one per base
// face; the level's own face and vertex numbering is never changed.
//
// Vertices and slots. Each vertex is *owned* by exactly one base face: the one of
// lowest rank among the base faces whose descendants use it. A vertex inside a base
// face is owned by it; a vertex on a shared base edge or at a base vertex (the
// boundary between faces, and so between leaves) is owned by the lowest-ranked face
// around it, and so by one leaf only. Vertices are then numbered in "slots": sorted by
// owner rank, ties by vertex index. The vertices a node owns are therefore a
// contiguous range of slots. The GPU buffers hold vertices in slot order
// (render/gpu_mesh.h), so a leaf's vertices are one contiguous range of each vertex
// buffer and a changed leaf is one vkCmdCopyBuffer region. Vertices used by no face
// (possible only in an imported base) come last, outside every leaf.
//
// Neighbours. Leaves A and B are neighbours when some face of one uses a vertex the
// other owns, or one face uses vertices both own. Hence: every face using a vertex of
// leaf A belongs to A or a neighbour of A, and every vertex that shares a face with a
// vertex of A is owned by A or a neighbour. A moved vertex changes the bounds of its
// leaf's neighbours and the normals of vertices owned by them (vertex_patch.h).
//
// Queries read the level mesh the BVH was built for; after its positions change, the
// writer calls verticesMoved() (MultiresMesh does), which refits the affected boxes.
// The order is fixed at build: orderId() identifies it, and a GPU buffer set uploaded
// in one order accepts partial updates only in that order.
//
// Threads: one writer (the mesh's). Queries are const and may run concurrently with
// each other, not with a writer.

#include "core/math/bounds.h"
#include "core/math/ray.h"
#include "core/mesh/raycast.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace cre {

struct Mesh;
class BaseBvh;

// A vertex found by LevelBvh::gather, and its distance from the sphere's centre.
struct GatherHit {
    uint32_t vertex = 0;
    float distance = 0.0f;

    friend bool operator==(const GatherHit&, const GatherHit&) = default;
};

// Consecutive level faces [first, first + count): the descendants of one base face.
struct FaceRun {
    uint32_t first = 0;
    uint32_t count = 0;
};

class LevelBvh {
  public:
    static constexpr uint32_t kNoIndex = 0xffffffffu;
    static constexpr uint32_t kDefaultLeafFaces = 1024;

    struct Node {
        Aabb bounds;
        uint32_t rankBegin = 0;
        uint32_t rankEnd = 0;
        uint32_t right = kNoIndex; // inner node: its second child (the first is the next node)
        uint32_t parent = kNoIndex;
        uint32_t leaf = kNoIndex; // a leaf's index, kNoIndex for an inner node
    };
    struct Leaf {
        uint32_t node = 0;
        uint32_t rankBegin = 0; // base faces [rankBegin, rankEnd), by rank
        uint32_t rankEnd = 0;
        uint32_t slotBegin = 0; // the vertices it owns, by slot
        uint32_t slotEnd = 0;
    };

    // The BVH of level `levelIndex` (0 = the base) of the multires mesh whose base is
    // `baseMesh`, ordered by `base`. Null if `level` is not that level (its face count
    // differs from what the base's corners predict) or has a face corner out of range.
    // `threads`: 0 picks a count from the level's size and the machine (one below
    // 65 536 faces); any count gives the same BVH.
    static std::shared_ptr<LevelBvh> build(std::shared_ptr<const BaseBvh> base, const Mesh& baseMesh,
                                           const Mesh& level, std::size_t levelIndex,
                                           uint32_t maxLeafFaces = kDefaultLeafFaces, unsigned threads = 0);

    uint64_t orderId() const { return m_orderId; }
    std::size_t levelIndex() const { return m_levelIndex; }

    // ---- Numbering ----
    uint32_t vertexCount() const { return static_cast<uint32_t>(m_vertexSlot.size()); }
    std::span<const uint32_t> slotVertex() const { return m_slotVertex; }
    uint32_t slotOf(uint32_t vertex) const { return m_vertexSlot[vertex]; }
    // Slots [0, ownedSlotCount()) belong to leaves; the rest are vertices of no face.
    uint32_t ownedSlotCount() const { return m_ownedSlots; }
    // The base face owning `vertex`, or kNoIndex for a vertex of no face.
    uint32_t ownerFace(uint32_t vertex) const;
    uint32_t leafOfVertex(uint32_t vertex) const;

    // ---- Structure ----
    const std::vector<Node>& nodes() const { return m_nodes; }
    const std::vector<Leaf>& leaves() const { return m_leaves; }
    std::span<const uint32_t> neighbours(uint32_t leaf) const;
    uint32_t baseFaceCount() const { return static_cast<uint32_t>(m_runs.size()); }
    FaceRun faceRun(uint32_t rank) const { return m_runs[rank]; }
    uint32_t baseFaceOfRank(uint32_t rank) const;
    uint32_t leafOfRank(uint32_t rank) const { return m_leafOfRank[rank]; }

    // ---- Queries on `level`, the mesh this was built for ----
    // The nearest hit in front of the ray origin (both sides of every face count). Ties
    // in distance go to the lower face, then the earlier fan triangle, so the result
    // does not depend on the traversal order.
    std::optional<RayHit> raycast(const Mesh& level, const Ray& ray) const;
    // Appends every vertex of a face within `radius` of `centre` (distance <= radius)
    // to `hits`, in leaf order; each vertex once.
    void gather(const Mesh& level, Vec3 centre, float radius, std::vector<GatherHit>& hits) const;

    // ---- Edits and dirty flags ----
    // The leaves owning `vertices`, each once, ascending.
    std::vector<uint32_t> leavesOwning(std::span<const uint32_t> vertices) const;
    // After `vertices` of `level` moved: marks the leaves owning them dirty and refits
    // the boxes of those leaves, their neighbours (whose faces may use the vertices)
    // and their ancestors.
    void verticesMoved(const Mesh& level, std::span<const uint32_t> vertices);
    void markDirty(uint32_t leaf);
    bool isDirty(uint32_t leaf) const { return m_dirty[leaf] != 0; }
    // The dirty leaves, ascending, and clears their flags (the GPU upload takes them).
    std::vector<uint32_t> takeDirtyLeaves();
    // Recomputes the boxes of `leaves` from `level` and then of their ancestors.
    void refitLeaves(const Mesh& level, std::span<const uint32_t> leaves);
    void refitAll(const Mesh& level);

    uint64_t allocatedBytes() const;

  private:
    LevelBvh() = default;
    Aabb leafBounds(const Mesh& level, const Leaf& leaf) const;
    void refitAncestors(uint32_t node);

    std::shared_ptr<const BaseBvh> m_base;
    std::size_t m_levelIndex = 0;
    uint64_t m_orderId = 0;
    std::vector<FaceRun> m_runs;         // per rank: that base face's faces at this level
    std::vector<uint32_t> m_vertexOwner; // per vertex: owner rank, or kNoIndex
    std::vector<uint32_t> m_vertexSlot;  // per vertex: its slot
    std::vector<uint32_t> m_slotVertex;  // per slot: its vertex
    uint32_t m_ownedSlots = 0;
    std::vector<Node> m_nodes;  // depth-first, parents before children
    std::vector<Leaf> m_leaves; // in rank (and slot) order
    std::vector<uint32_t> m_leafOfRank;
    std::vector<uint32_t> m_neighbourStarts; // compressed rows: leaf -> neighbour leaves
    std::vector<uint32_t> m_neighbours;
    std::vector<uint8_t> m_dirty; // per leaf
};

} // namespace cre
