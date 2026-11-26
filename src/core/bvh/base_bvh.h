#pragma once

// The order of a mesh's base faces that its bounding-volume hierarchy is built on
// (ARCHITECTURE §2.2 "BVH over base faces", ADR-009).
//
// Build: recursive median split. A range of faces is split into two halves of equal
// size (the lower half gets the smaller one when the count is odd) along the longest
// axis of the bounding box of the range's face centroids; within an axis, faces are
// compared by centroid coordinate and then by face index, so the order is total and
// the result is the same on every platform and standard library (each half is a
// unique set, whatever order std::nth_element leaves inside it). Ranges of one face
// stop the recursion.
//
// Because every split is at the middle of its range, the tree needs no stored nodes:
// the root is ranks [0, faceCount()), and a range [begin, end) of two or more faces
// has the children [begin, splitPoint) and [splitPoint, end). What is stored is the
// permutation: the "rank" of every face in that order and its inverse. Any node of the
// tree is therefore a contiguous range of ranks, which is what lets each level's BVH
// leaf own a contiguous range of base faces and, through them, of level vertices
// (level_bvh.h).
//
// The tree is built once per base mesh from its positions at that moment; sculpting
// later only refits the bounding boxes of each level's nodes, never the order.

#include <cstdint>
#include <vector>

namespace cumadh {

struct Mesh;

class BaseBvh {
  public:
    BaseBvh() = default;
    // Every face's corners must be in range (subdivision.h cornersInRange). `threads`:
    // 0 picks a count from the base's size and the machine (one below 65 536 faces);
    // any count gives the same order.
    explicit BaseBvh(const Mesh& base, unsigned threads = 0);

    uint32_t faceCount() const { return static_cast<uint32_t>(m_faceOfRank.size()); }
    uint32_t faceOfRank(uint32_t rank) const { return m_faceOfRank[rank]; }
    uint32_t rankOfFace(uint32_t face) const { return m_rankOfFace[face]; }

    // Where the implicit tree splits the rank range [begin, end) (end - begin >= 2).
    static uint32_t splitPoint(uint32_t begin, uint32_t end) { return begin + (end - begin) / 2; }

    uint64_t allocatedBytes() const;

  private:
    std::vector<uint32_t> m_faceOfRank;
    std::vector<uint32_t> m_rankOfFace;
};

} // namespace cumadh
