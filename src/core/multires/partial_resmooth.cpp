#include "core/multires/partial_resmooth.h"

#include "core/bvh/level_bvh.h"
#include "core/mesh/index_map.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"

#include <algorithm>

namespace cumadh {
namespace {

constexpr uint32_t kMissing = IndexMap::kMissing;

// The level-`level` faces of the flagged base faces, as runs in ascending face order
// (level_bvh.h gives the formula).
std::vector<FaceRun> runsOf(const Mesh& base, std::span<const uint8_t> region, std::size_t level) {
    std::vector<FaceRun> runs;
    const unsigned shift = level == 0 ? 0u : static_cast<unsigned>(2 * (level - 1));
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        if (region[f] != 0) {
            const Face& face = base.faces[f];
            runs.push_back(level == 0 ? FaceRun{f, 1}
                                      : FaceRun{face.firstCorner << shift, face.cornerCount << shift});
        }
    }
    return runs;
}

// Where `vertex` sits in `corners`, or kMissing.
uint32_t positionIn(std::span<const uint32_t> corners, uint32_t vertex) {
    for (uint32_t i = 0; i < corners.size(); ++i) {
        if (corners[i] == vertex) {
            return i;
        }
    }
    return kMissing;
}

// The faces around every vertex of some faces of a mesh, in ascending face order.
class LocalFaces {
  public:
    // False if a face uses a vertex twice (OpenSubdiv treats that as non-manifold).
    bool build(const Mesh& mesh, std::span<const FaceRun> runs) {
        std::vector<uint32_t> counts;
        for (const FaceRun& run : runs) {
            for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                const std::span<const uint32_t> corners = mesh.faceVertices(f);
                for (std::size_t i = 0; i < corners.size(); ++i) {
                    if (std::find(corners.begin() + static_cast<std::ptrdiff_t>(i) + 1, corners.end(),
                                  corners[i]) != corners.end()) {
                        return false;
                    }
                    bool inserted = false;
                    const uint32_t id = m_local.insert(corners[i], inserted);
                    if (inserted) {
                        counts.push_back(0);
                    }
                    ++counts[id];
                }
            }
        }
        m_starts.assign(counts.size() + 1, 0);
        for (std::size_t i = 0; i < counts.size(); ++i) {
            m_starts[i + 1] = m_starts[i] + counts[i];
        }
        m_faces.resize(m_starts.back());
        std::vector<uint32_t> next(m_starts.begin(), m_starts.end() - 1);
        for (const FaceRun& run : runs) {
            for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                for (const uint32_t v : mesh.faceVertices(f)) {
                    m_faces[next[m_local.find(v)]++] = f;
                }
            }
        }
        return true;
    }

    std::span<const uint32_t> around(uint32_t vertex) const {
        const uint32_t id = m_local.find(vertex);
        return id == kMissing ? std::span<const uint32_t>{}
                              : std::span<const uint32_t>(m_faces.data() + m_starts[id],
                                                          m_faces.data() + m_starts[id + 1]);
    }

  private:
    IndexMap m_local;
    std::vector<uint32_t> m_starts;
    std::vector<uint32_t> m_faces;
};

// OpenSubdiv's PrimvarRefiner stencils (far/primvarRefiner.h, sdc/catmarkScheme.h) for
// the rules of subdivision.h: Catmull-Clark, boundary edges and corners sharp, no
// creases. Every value starts at zero and each weighted term is added in OpenSubdiv's
// order as `sum = sum + value * weight`, which is how subdivision.cpp's primvar views
// accumulate too.
class Stencils {
  public:
    Stencils(const Mesh& coarse, const LocalFaces& around, const Mesh& fine, std::span<Vec3> smoothed)
        : m_coarse(coarse), m_around(around), m_fine(fine), m_smoothed(smoothed),
          m_facePointsStart(coarse.vertexCount()) {}

    // The level vertices recomputed so far, and their index in that list.
    const std::vector<uint32_t>& recomputed() const { return m_recomputed; }
    const IndexMap& indexOf() const { return m_indexOf; }

    // The child of coarse face g: the average of its corners (mask 1/n each).
    void facePoint(uint32_t g) {
        const std::span<const uint32_t> corners = m_coarse.faceVertices(g);
        const float weight = 1.0f / static_cast<float>(corners.size());
        Vec3 sum{};
        for (const uint32_t v : corners) {
            sum = sum + m_coarse.positions[v] * weight;
        }
        store(m_facePointsStart + g, sum);
    }

    // The child of edge j of coarse face g (from corner j to corner j + 1).
    bool edgePoint(uint32_t g, uint32_t j) {
        const std::span<const uint32_t> corners = m_coarse.faceVertices(g);
        const auto n = static_cast<uint32_t>(corners.size());
        // Child j of g holds the edge's child: at corner j + 1 of a quad's child, else
        // at corner 1 (vtr/quadRefinement.cpp).
        const std::span<const uint32_t> child = m_fine.faceVertices(m_coarse.faces[g].firstCorner + j);
        const uint32_t fineVertex = child[n == 4 ? (j + 1) % 4 : 1];
        if (m_indexOf.find(fineVertex) != kMissing) {
            return true;
        }
        const uint32_t a = corners[j];
        const uint32_t b = corners[(j + 1) % n];
        // The faces using the edge, in face order, and whether each runs a -> b.
        uint32_t faces[2] = {0, 0};
        bool forward[2] = {false, false};
        uint32_t count = 0;
        for (const uint32_t h : m_around.around(a)) {
            const std::span<const uint32_t> hc = m_coarse.faceVertices(h);
            const uint32_t k = positionIn(hc, a);
            const uint32_t size = static_cast<uint32_t>(hc.size());
            const bool ab = hc[(k + 1) % size] == b;
            const bool ba = hc[(k + size - 1) % size] == b;
            if (ab || ba) {
                if (count == 2) {
                    return false; // three faces on one edge
                }
                faces[count] = h;
                forward[count] = ab;
                ++count;
            }
        }
        if (count == 0 || (count == 2 && forward[0] == forward[1])) {
            return false; // (cannot happen) or two faces wound the same way along it
        }
        // The edge's vertices in the order of the first face that uses it.
        const Vec3 p0 = m_coarse.positions[forward[0] ? a : b];
        const Vec3 p1 = m_coarse.positions[forward[0] ? b : a];
        Vec3 sum{};
        if (count == 1) { // boundary: a crease, the midpoint
            sum = sum + p0 * 0.5f;
            sum = sum + p1 * 0.5f;
        } else { // smooth: the ends and the two face points, a quarter each
            sum = sum + p0 * 0.25f;
            sum = sum + p1 * 0.25f;
            sum = sum + m_smoothed[m_facePointsStart + faces[0]] * 0.25f;
            sum = sum + m_smoothed[m_facePointsStart + faces[1]] * 0.25f;
        }
        store(fineVertex, sum);
        return true;
    }

    // The child of coarse vertex w (it keeps w's index).
    bool vertexPoint(uint32_t w) {
        if (m_indexOf.find(w) != kMissing) {
            return true;
        }
        const std::span<const uint32_t> faces = m_around.around(w);
        const auto n = static_cast<uint32_t>(faces.size());
        m_next.resize(n);
        m_previous.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            const std::span<const uint32_t> corners = m_coarse.faceVertices(faces[i]);
            const uint32_t k = positionIn(corners, w);
            const auto size = static_cast<uint32_t>(corners.size());
            m_next[i] = corners[(k + 1) % size];
            m_previous[i] = corners[(k + size - 1) % size];
        }
        const auto facesWithNext = [this, n](uint32_t vertex) {
            return static_cast<uint32_t>(std::count(m_next.begin(), m_next.begin() + n, vertex));
        };
        const auto facesWithPrevious = [this, n](uint32_t vertex) {
            return static_cast<uint32_t>(std::count(m_previous.begin(), m_previous.begin() + n, vertex));
        };
        // Manifold: each edge is used at most once in each direction, and the open ends
        // of the fan are one leaving and one arriving boundary edge, or none.
        uint32_t leaving = kMissing;
        uint32_t arriving = kMissing;
        for (uint32_t i = 0; i < n; ++i) {
            if (facesWithNext(m_next[i]) != 1 || facesWithPrevious(m_previous[i]) != 1) {
                return false;
            }
            if (facesWithPrevious(m_next[i]) == 0) {
                if (leaving != kMissing) {
                    return false;
                }
                leaving = i;
            }
            if (facesWithNext(m_previous[i]) == 0) {
                if (arriving != kMissing) {
                    return false;
                }
                arriving = i;
            }
        }
        const bool boundary = leaving != kMissing;
        if (boundary != (arriving != kMissing)) {
            return false;
        }

        // Counter-clockwise walk (vtr/level.cpp orderVertexFacesAndEdges): from the
        // lowest face, or from the face whose boundary edge leaves w, each next face is
        // the one across the edge arriving at w in the current one.
        m_order.assign(1, boundary ? leaving : 0);
        for (uint32_t step = 1; step < n; ++step) {
            const uint32_t across = m_previous[m_order.back()];
            const auto found = std::find(m_next.begin(), m_next.begin() + n, across);
            if (found == m_next.begin() + n) {
                return false; // two fans meet at w
            }
            const auto next = static_cast<uint32_t>(found - m_next.begin());
            if (std::find(m_order.begin(), m_order.end(), next) != m_order.end()) {
                return false;
            }
            m_order.push_back(next);
        }
        // Edges: the one leaving w in the first face, then the one arriving at w in each
        // face in turn (all n of them on a boundary, where the last one is open).
        const uint32_t edgeCount = boundary ? n + 1 : n;
        m_opposite.assign(1, m_next[m_order[0]]);
        for (uint32_t e = 1; e < edgeCount; ++e) {
            m_opposite.push_back(m_previous[m_order[e - 1]]);
        }

        const Vec3 p = m_coarse.positions[w];
        Vec3 sum{};
        if (boundary && n == 1) { // a corner: sharp, stays put
            sum = sum + p * 1.0f;
        } else if (boundary) { // a crease along the boundary: 3/4 w + 1/8 each boundary neighbour
            for (uint32_t e = 0; e < edgeCount; ++e) {
                const float weight = e == 0 || e == edgeCount - 1 ? 0.125f : 0.0f;
                sum = sum + m_coarse.positions[m_opposite[e]] * weight;
            }
            sum = sum + p * 0.75f;
        } else { // smooth: (n - 2)/n w + 1/n^2 each face point and each neighbour
            const float faceWeight = 1.0f / static_cast<float>(n * n);
            const float vertexWeight = static_cast<float>(n - 2) / static_cast<float>(n);
            for (const uint32_t i : m_order) {
                sum = sum + m_smoothed[m_facePointsStart + faces[i]] * faceWeight;
            }
            for (const uint32_t opposite : m_opposite) {
                sum = sum + m_coarse.positions[opposite] * faceWeight;
            }
            sum = sum + p * vertexWeight;
        }
        store(w, sum);
        return true;
    }

  private:
    void store(uint32_t fineVertex, Vec3 value) {
        m_smoothed[fineVertex] = value;
        bool inserted = false;
        m_indexOf.insert(fineVertex, inserted);
        if (inserted) {
            m_recomputed.push_back(fineVertex);
        }
    }

    const Mesh& m_coarse;
    const LocalFaces& m_around;
    const Mesh& m_fine;
    std::span<Vec3> m_smoothed;
    uint32_t m_facePointsStart; // face children follow the vertex children
    IndexMap m_indexOf;
    std::vector<uint32_t> m_recomputed;
    // Scratch for vertexPoint.
    std::vector<uint32_t> m_next;
    std::vector<uint32_t> m_previous;
    std::vector<uint32_t> m_order;
    std::vector<uint32_t> m_opposite;
};

} // namespace

CompressedRows baseVertexFaces(const Mesh& base) {
    CompressedRows rows;
    rows.starts.assign(base.positions.size() + 1, 0);
    for (const uint32_t v : base.corners) {
        ++rows.starts[v + 1];
    }
    for (std::size_t v = 0; v < base.positions.size(); ++v) {
        rows.starts[v + 1] += rows.starts[v];
    }
    rows.values.resize(base.corners.size());
    std::vector<uint32_t> next(rows.starts.begin(), rows.starts.end() - 1);
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        for (const uint32_t v : base.faceVertices(f)) {
            rows.values[next[v]++] = f;
        }
    }
    return rows;
}

uint32_t resmoothReach(std::size_t edited, std::size_t level) {
    uint64_t rings = 0; // t_j, in level-j face rings
    for (std::size_t j = edited + 1; j <= level; ++j) {
        rings = 2 * (rings + 1) + 1;
    }
    const uint64_t across = uint64_t{1} << level; // level faces across one base face
    return static_cast<uint32_t>((rings + across - 1) / across);
}

void growRegion(const Mesh& base, const CompressedRows& vertexFaces, std::vector<uint8_t>& region,
                uint32_t rings) {
    std::vector<uint8_t> grown;
    for (uint32_t ring = 0; ring < rings; ++ring) {
        grown = region;
        for (uint32_t f = 0; f < base.faceCount(); ++f) {
            if (region[f] == 0) {
                continue;
            }
            for (const uint32_t v : base.faceVertices(f)) {
                for (const uint32_t g : vertexFaces.row(v)) {
                    grown[g] = 1;
                }
            }
        }
        region.swap(grown);
    }
}

bool resmoothRegion(const Mesh& base, const CompressedRows& vertexFaces, std::size_t index,
                    const Mesh& coarse, std::span<const uint8_t> region, const LevelArrays& level,
                    uint64_t* recomputed) {
    if (index == 0) {
        return false;
    }
    // Every face around a vertex of the region lies in a base face sharing a vertex
    // with it: one ring more gives complete face lists at both levels.
    std::vector<uint8_t> around(region.begin(), region.end());
    growRegion(base, vertexFaces, around, 1);
    LocalFaces coarseAround;
    if (!coarseAround.build(coarse, runsOf(base, around, index - 1))) {
        return false;
    }

    // Smoothed positions: face points first, since edge and vertex points use them.
    const std::vector<FaceRun> coarseRuns = runsOf(base, region, index - 1);
    Stencils stencils(coarse, coarseAround, level.topology, level.smoothed);
    for (const FaceRun& run : coarseRuns) {
        for (uint32_t g = run.first; g < run.first + run.count; ++g) {
            stencils.facePoint(g);
        }
    }
    for (const FaceRun& run : coarseRuns) {
        for (uint32_t g = run.first; g < run.first + run.count; ++g) {
            for (uint32_t j = 0; j < coarse.faces[g].cornerCount; ++j) {
                if (!stencils.edgePoint(g, j)) {
                    return false;
                }
            }
        }
    }
    for (const FaceRun& run : coarseRuns) {
        for (uint32_t g = run.first; g < run.first + run.count; ++g) {
            for (const uint32_t w : coarse.faceVertices(g)) {
                if (!stencils.vertexPoint(w)) {
                    return false;
                }
            }
        }
    }

    // Frames of the recomputed vertices, from the faces around them in face order
    // (computeTangentFrames, one vertex at a time), then the final positions.
    const std::vector<uint32_t>& vertices = stencils.recomputed();
    const IndexMap& indexOf = stencils.indexOf();
    std::vector<TangentFrame> frames(vertices.size(), kFrameAccumulator);
    const Mesh& fine = level.topology;
    for (const FaceRun& run : runsOf(base, around, index)) {
        for (uint32_t f = run.first; f < run.first + run.count; ++f) {
            const std::span<const uint32_t> corners = fine.faceVertices(f);
            bool touches = false;
            for (const uint32_t v : corners) {
                touches = touches || indexOf.find(v) != kMissing;
            }
            if (!touches) {
                continue;
            }
            const Vec3 weighted = polygonNormalTimesTwoArea(fine, level.smoothed, f);
            for (std::size_t i = 0; i < corners.size(); ++i) {
                const uint32_t id = indexOf.find(corners[i]);
                if (id != kMissing) {
                    addFaceToFrame(frames[id], weighted,
                                   level.smoothed[corners[(i + 1) % corners.size()]] -
                                       level.smoothed[corners[i]]);
                }
            }
        }
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const uint32_t v = vertices[i];
        finishFrame(frames[i]);
        level.frames[v] = frames[i];
        level.positions[v] =
            level.smoothed[v] + frames[i].toWorld(layeredOffset(level.detail[v], level.layers, v));
    }
    if (recomputed != nullptr) {
        *recomputed = vertices.size();
    }
    return true;
}

} // namespace cumadh
