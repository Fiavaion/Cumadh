#include "core/mesh/topological_mirror.h"

#include "core/math/bounds.h"
#include "core/mesh/adjacency.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <optional>
#include <utility>

namespace cumadh {
namespace {

constexpr uint32_t kNone = MirrorMap::kNone;

uint32_t wrap(int64_t value, uint32_t n) {
    const int64_t m = value % static_cast<int64_t>(n);
    return static_cast<uint32_t>(m < 0 ? m + n : m);
}

// The corner of `face` holding `from` whose next corner holds `to`, if any.
std::optional<uint32_t> cornerOfDirectedEdge(const Mesh& mesh, uint32_t face, uint32_t from, uint32_t to) {
    const std::span<const uint32_t> v = mesh.faceVertices(face);
    const auto n = static_cast<uint32_t>(v.size());
    for (uint32_t i = 0; i < n; ++i) {
        if (v[i] == from && v[(i + 1) % n] == to) {
            return i;
        }
    }
    return std::nullopt;
}

class Flood {
  public:
    Flood(const Mesh& mesh, const Adjacency& adjacency) : m_mesh(mesh), m_adjacency(adjacency) {
        m_map.vertex.assign(mesh.vertexCount(), kNone);
        m_map.face.assign(mesh.faceCount(), kNone);
        m_map.cornerKey.assign(mesh.faceCount(), 0);
    }

    MirrorResult run(uint32_t a, uint32_t b) {
        MirrorResult result;
        const std::optional<uint32_t> edge = m_adjacency.findEdge(a, b);
        if (!edge) {
            result.error = "the seed vertices do not share an edge";
            return result;
        }
        const std::span<const uint32_t> faces = m_adjacency.facesAroundEdge(*edge);
        if (faces.size() != 2) {
            result.error =
                faces.size() < 2 ? "the seed edge is on a border" : "the seed edge is non-manifold";
            return result;
        }
        uint32_t f1 = faces[0];
        uint32_t f2 = faces[1];
        std::optional<uint32_t> i = cornerOfDirectedEdge(m_mesh, f1, a, b);
        if (!i) {
            std::swap(a, b); // f1 runs b -> a
            i = cornerOfDirectedEdge(m_mesh, f1, a, b);
        }
        const std::optional<uint32_t> m = cornerOfDirectedEdge(m_mesh, f2, b, a);
        if (!i || !m) {
            result.error = "the faces at the seed edge are not consistently oriented";
            return result;
        }
        // Corner i (a) of f1 -> corner m + 1 (a) of f2, so k = i + m + 1.
        if (!pair(f1, f2, *i + *m + 1)) {
            result.error = m_error;
            return result;
        }
        while (!m_queue.empty()) {
            const uint32_t f = m_queue.front();
            m_queue.pop_front();
            if (!visit(f)) {
                result.error = m_error;
                return result;
            }
        }
        for (uint32_t v = 0; v < m_map.vertex.size(); ++v) {
            if (m_map.vertex[v] != kNone) {
                ++m_map.mappedVertices;
                m_map.centreVertices += m_map.vertex[v] == v ? 1u : 0u;
            }
        }
        result.map = std::move(m_map);
        return result;
    }

  private:
    bool fail(std::string why) {
        m_error = std::move(why);
        return false;
    }

    // Pairs f with g, corner j of f with corner (k - j) mod n of g.
    bool pair(uint32_t f, uint32_t g, int64_t k) {
        const uint32_t n = m_mesh.faces[f].cornerCount;
        if (m_mesh.faces[g].cornerCount != n) {
            return fail("mirrored faces have different corner counts");
        }
        if (n > 255) {
            return fail("a face has more than 255 corners");
        }
        const auto key = static_cast<uint8_t>(wrap(k, n));
        for (const auto& [x, y] : {std::pair{f, g}, std::pair{g, f}}) {
            if (m_map.face[x] == kNone) {
                continue;
            }
            if (m_map.face[x] != y || m_map.cornerKey[x] != key) {
                return fail("a face would mirror two different faces");
            }
        }
        if (m_map.face[f] != kNone) {
            return true; // already paired this way
        }
        m_map.face[f] = g;
        m_map.face[g] = f;
        m_map.cornerKey[f] = key; // the reversed rotation is its own inverse: same key both ways
        m_map.cornerKey[g] = key;
        m_queue.push_back(f);
        return true;
    }

    bool pairVertices(uint32_t v, uint32_t w) {
        for (const auto& [x, y] : {std::pair{v, w}, std::pair{w, v}}) {
            if (m_map.vertex[x] != kNone && m_map.vertex[x] != y) {
                return fail("a vertex would mirror two different vertices");
            }
        }
        m_map.vertex[v] = w;
        m_map.vertex[w] = v;
        return true;
    }

    // The face across edge (from, to) of `face`: kNone on a border, nullopt if
    // non-manifold.
    std::optional<uint32_t> across(uint32_t face, uint32_t from, uint32_t to) const {
        const std::optional<uint32_t> edge = m_adjacency.findEdge(from, to);
        if (!edge) {
            return kNone; // degenerate: no edge
        }
        const std::span<const uint32_t> faces = m_adjacency.facesAroundEdge(*edge);
        if (faces.size() > 2) {
            return std::nullopt;
        }
        for (const uint32_t g : faces) {
            if (g != face) {
                return g;
            }
        }
        return kNone;
    }

    bool visit(uint32_t f) {
        const uint32_t g = m_map.face[f];
        const int64_t k = m_map.cornerKey[f];
        const std::span<const uint32_t> fv = m_mesh.faceVertices(f);
        const std::span<const uint32_t> gv = m_mesh.faceVertices(g);
        const auto n = static_cast<uint32_t>(fv.size());
        const auto sigma = [&](int64_t j) { return wrap(k - j, n); };
        for (uint32_t j = 0; j < n; ++j) {
            if (!pairVertices(fv[j], gv[sigma(j)])) {
                return false;
            }
        }
        for (uint32_t j = 0; j < n; ++j) {
            // Edge j of f runs fv[j] -> fv[j + 1]; its mirror runs gv[sigma(j + 1)] ->
            // gv[sigma(j)] in g (x -> y below), edge sigma(j) - 1 of g.
            const uint32_t p = fv[j];
            const uint32_t q = fv[(j + 1) % n];
            const uint32_t x = gv[sigma(j + 1)];
            const uint32_t y = gv[sigma(j)];
            const std::optional<uint32_t> h = across(f, p, q);
            const std::optional<uint32_t> hMirror = across(g, x, y);
            if (!h || !hMirror) {
                return fail("the mesh has a non-manifold edge");
            }
            if ((*h == kNone) != (*hMirror == kNone)) {
                return fail("a border edge mirrors an inner edge");
            }
            if (*h == kNone) {
                continue;
            }
            // h runs q -> p, the mirror face runs y -> x (consistent orientation).
            const std::optional<uint32_t> s = cornerOfDirectedEdge(m_mesh, *h, q, p);
            const std::optional<uint32_t> t = cornerOfDirectedEdge(m_mesh, *hMirror, y, x);
            if (!s || !t) {
                return fail("neighbouring faces are not consistently oriented");
            }
            // Corner s (q) of h -> corner t + 1 (x, q's mirror): k = s + t + 1.
            if (!pair(*h, *hMirror, static_cast<int64_t>(*s) + *t + 1)) {
                return false;
            }
        }
        return true;
    }

    const Mesh& m_mesh;
    const Adjacency& m_adjacency;
    MirrorMap m_map;
    std::deque<uint32_t> m_queue;
    std::string m_error;
};

float coordinate(Vec3 p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

} // namespace

MirrorResult buildTopologicalMirror(const Mesh& mesh, uint32_t a, uint32_t b) {
    if (a >= mesh.vertexCount() || b >= mesh.vertexCount() || a == b) {
        MirrorResult result;
        result.error = "the seed edge is not an edge of the mesh";
        return result;
    }
    const Adjacency adjacency = buildAdjacency(mesh);
    return Flood(mesh, adjacency).run(a, b);
}

MirrorResult detectCentreEdge(const Mesh& mesh, int axis, Edge* seed, uint32_t maxCandidates) {
    MirrorResult best;
    best.error = "the mesh has no edges";
    if (mesh.vertexCount() == 0 || mesh.faceCount() == 0) {
        return best;
    }
    const Adjacency adjacency = buildAdjacency(mesh);
    const float centre = coordinate(boundsOf(mesh.positions).center(), axis);

    // Candidates: inner edges ranked by how far their ends are from the plane, relative
    // to their length (a centre-line edge runs along the plane).
    struct Candidate {
        float score;
        uint32_t edge;
    };
    std::vector<Candidate> candidates;
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        if (adjacency.facesAroundEdge(e).size() != 2) {
            continue;
        }
        const Vec3 p = mesh.positions[adjacency.edges[e].v0];
        const Vec3 q = mesh.positions[adjacency.edges[e].v1];
        const float off = std::fabs(coordinate(p, axis) - centre) + std::fabs(coordinate(q, axis) - centre);
        const float edgeLength = length(q - p);
        if (edgeLength > 0.0f) {
            candidates.push_back({off / edgeLength, e});
        }
    }
    const std::size_t count = std::min<std::size_t>(candidates.size(), maxCandidates);
    std::partial_sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(count),
                      candidates.end(), [](const Candidate& l, const Candidate& r) {
                          return l.score < r.score || (l.score == r.score && l.edge < r.edge);
                      });

    best.error = "no centre-line edge gives a consistent mirror";
    for (std::size_t i = 0; i < count; ++i) {
        const Edge edge = adjacency.edges[candidates[i].edge];
        MirrorResult result = Flood(mesh, adjacency).run(edge.v0, edge.v1);
        if (!result.ok()) {
            continue;
        }
        if (best.ok() && result.map.mappedVertices <= best.map.mappedVertices) {
            continue;
        }
        best = std::move(result);
        if (seed != nullptr) {
            *seed = edge;
        }
        if (2ull * best.map.mappedVertices >= mesh.vertexCount()) {
            break; // the main piece: a smaller one (an eye) could only map less
        }
    }
    return best;
}

} // namespace cumadh
