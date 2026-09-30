#pragma once

// The faces around a dab's vertices (ARCHITECTURE §3 stroke pipeline, between `gather`
// and `op->apply`): the dab's average normal (MUDBOX_PARITY §3 "Direction ... Average
// Normal"), the area-weighted average position (the plane brushes' plane point), and,
// on request, the mean of each vertex's edge neighbours (Smooth, Amplify, Foamy) and
// each vertex's normal (Bulge, Foamy).
//
// Subdivision levels keep no adjacency (a 40 M-face level's would cost more than the
// level), so both come from a local scan. Every face that uses a vertex of BVH leaf L
// belongs to L or to a neighbour of L (level_bvh.h), so the scan visits the leaves
// owning the dab's vertices and their neighbours, in ascending leaf order, and each of
// their faces once (a face belongs to one leaf). Sums therefore run in a fixed order and
// give the same bits on every platform (cre_sculpt compiles without floating-point
// contraction), which the brushes' golden tests rely on.
//
//   average normal   the sum of the Newell normals (normal x twice the area) of every
//                    face using a dab vertex, normalised; zero if they have no area
//   average position the mean of those faces' centroids (corner means) weighted by
//                    their areas; the mean of the dab vertices if they have no area
//   vertex normal    per dab vertex, the sum of the Newell normals of the faces using
//                    it, normalised (zero if they have no area)
//   neighbour mean   per dab vertex, the mean of the far ends of the face edges at it,
//                    each edge once per face that has it (an edge between two faces
//                    counts twice, a border edge once); a vertex on no edge keeps its
//                    own position
//
// A DabRegion keeps its scratch arrays between dabs (a bit per level vertex, a flag per
// leaf); one per stroke worker. Not thread-safe.

#include "core/math/vec.h"

#include <cstdint>
#include <span>
#include <vector>

namespace cre {
struct Mesh;
class LevelBvh;
} // namespace cre

namespace cre::sculpt {

class DabRegion {
  public:
    // Scans the faces around `vertices` (distinct vertices of `level`, which `bvh` was
    // built for). `withNeighbours`: also compute neighbourMean().
    // `withVertexNormals`: also compute vertexNormal().
    void scan(const Mesh& level, const LevelBvh& bvh, std::span<const uint32_t> vertices, bool withNeighbours,
              bool withVertexNormals = false);

    Vec3 averageNormal() const { return m_normal; }
    Vec3 averagePosition() const { return m_position; }
    // Parallel to the scanned vertices; empty unless `withNeighbours`.
    std::span<const Vec3> neighbourMean() const { return m_mean; }
    // Parallel to the scanned vertices; empty unless `withVertexNormals`.
    std::span<const Vec3> vertexNormal() const { return m_vertexNormal; }
    // Faces the last scan read (for the benchmark).
    uint64_t facesScanned() const { return m_facesScanned; }

  private:
    // The index in the scanned span of dab vertex v (v must be in the dab).
    uint32_t indexOf(uint32_t v) const;

    std::vector<uint64_t> m_inDab;    // a bit per level vertex, all clear between scans
    std::vector<uint8_t> m_leafSeen;  // a flag per leaf, all clear between scans
    std::vector<uint32_t> m_leaves;   // leaves to scan
    std::vector<uint64_t> m_byVertex; // (vertex << 32) | index, sorted: vertex -> index
    std::vector<Vec3> m_sum;
    std::vector<uint32_t> m_count;
    std::vector<Vec3> m_mean;
    std::vector<Vec3> m_vertexNormal;
    Vec3 m_normal;
    Vec3 m_position;
    uint64_t m_facesScanned = 0;
};

} // namespace cre::sculpt
