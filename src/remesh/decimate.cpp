#include "remesh/decimate.h"

#include "core/math/parallel_for.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <iterator>
#include <limits>
#include <new>
#include <utility>

namespace cumadh::remesh {
namespace {

// Planes through a constrained edge, perpendicular to its triangle, weigh this many times
// the edge's squared length: well above the area weight of the triangles beside it (about
// half the squared length), so moving a chain's vertex off the chain's line costs more
// than any ordinary collapse near it.
constexpr double kChainWeight = 10.0;

// A collapse may turn a remaining triangle's normal by up to acos(0.2), about 78 degrees.
constexpr double kMinNormalCos = 0.2;

// A chain vertex where the chain turns by more than 45 degrees (a border's corner) stays.
constexpr double kMinChainCos = 0.7071;

// Garland and Heckbert's quadric: the sum over planes n.p + d = 0 of weight (n.p + d)^2,
// with the total weight beside it to turn the sum into a mean.
struct Quadric {
    double a2 = 0, ab = 0, ac = 0, ad = 0, b2 = 0, bc = 0, bd = 0, c2 = 0, cd = 0, d2 = 0;
    double weight = 0;

    void addPlane(double a, double b, double c, double d, double w) {
        a2 += w * a * a;
        ab += w * a * b;
        ac += w * a * c;
        ad += w * a * d;
        b2 += w * b * b;
        bc += w * b * c;
        bd += w * b * d;
        c2 += w * c * c;
        cd += w * c * d;
        d2 += w * d * d;
        weight += w;
    }
    Quadric& operator+=(const Quadric& q) {
        a2 += q.a2;
        ab += q.ab;
        ac += q.ac;
        ad += q.ad;
        b2 += q.b2;
        bc += q.bc;
        bd += q.bd;
        c2 += q.c2;
        cd += q.cd;
        d2 += q.d2;
        weight += q.weight;
        return *this;
    }
    // The mean squared distance from `p` to the planes (0 without any).
    double meanSquared(Vec3 p) const {
        if (weight <= 0.0) {
            return 0.0;
        }
        const double x = p.x, y = p.y, z = p.z;
        const double sum = a2 * x * x + 2 * ab * x * y + 2 * ac * x * z + 2 * ad * x + b2 * y * y +
                           2 * bc * y * z + 2 * bd * y + c2 * z * z + 2 * cd * z + d2;
        return std::max(0.0, sum / weight);
    }
};

struct DVec {
    double x = 0, y = 0, z = 0;
};
DVec toD(Vec3 v) { return {v.x, v.y, v.z}; }
DVec sub(DVec a, DVec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
DVec crossD(DVec a, DVec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double dotD(DVec a, DVec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double lengthD(DVec a) { return std::sqrt(dotD(a, a)); }

// What a vertex may do: move freely onto any neighbour, move only along its chain, or stay.
enum class Kind : uint8_t { Free, Chain, Locked };

// Kinds of constrained edge; a vertex whose constrained edges are of two kinds stays.
enum ChainType : uint8_t { kBorder = 1, kSeam = 2, kFreezeBorder = 4 };

constexpr uint32_t kNone = 0xffffffffu;

struct Candidate {
    double cost;
    uint32_t u;
    uint32_t v;
};
// Cheapest first; ties by vertex, so the order is the same on every run.
bool cheaper(const Candidate& a, const Candidate& b) {
    if (a.cost != b.cost) {
        return a.cost < b.cost;
    }
    return a.u < b.u;
}

bool sameBits(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }

class Decimator {
  public:
    Decimator(const Mesh& input, const DecimateOptions& options) : m_options(options) {
        m_positions = input.positions;
        m_hasUv = !input.uvs.empty() && input.uvs.size() == input.corners.size();
        m_freeze = input.freeze;
        triangulate(input);
    }

    DecimateResult run() {
        DecimateResult result;
        result.inputTriangles = m_inputTriangles;
        uint64_t target = m_options.targetTriangles;
        if (target == 0) {
            const double ratio = std::clamp(static_cast<double>(m_options.ratio), 0.0, 1.0);
            target = static_cast<uint64_t>(std::llround(ratio * static_cast<double>(m_inputTriangles)));
        }
        buildAdjacency();
        classify();
        // In passes (as meshoptimizer's simplifier does, rather than one priority queue):
        // every vertex's cheapest move is costed, the moves are sorted and taken cheapest
        // first, each vertex moved or moved onto at most once a pass, so no move is taken at
        // a stale cost. Each move is checked against the mesh as it is then. Passes repeat
        // until the target is reached.
        const double maxCost = m_options.maxError > 0.0f
                                   ? static_cast<double>(m_options.maxError) * m_options.maxError
                                   : std::numeric_limits<double>::infinity();
        bool widen = false; // the last pass moved nothing under its limit: try every move
        while (m_live > target) {
            const uint64_t moved = pass(target, maxCost, widen, result);
            if (result.cancelled) {
                return result;
            }
            if (moved > 0) {
                widen = false;
            } else if (!widen && !m_limitedByError) {
                widen = true;
            } else {
                result.stoppedByConstraints = !m_limitedByError;
                break;
            }
        }
        output(result);
        result.ok = true;
        return result;
    }

  private:
    struct Plan {
        uint32_t u = kNone;
        uint32_t v = kNone;
        std::vector<uint32_t> removed; // triangles with both ends: they go
        std::vector<uint32_t> moved;   // u's other triangles: u becomes v in them
        std::vector<Vec2> movedUv;     // the UV v takes in each moved triangle
    };

    void triangulate(const Mesh& input) {
        m_triangles.reserve(input.corners.size());
        if (m_hasUv) {
            m_uvs.reserve(input.corners.size());
        }
        for (uint32_t f = 0; f < input.faceCount(); ++f) {
            const Face& face = input.faces[f];
            for (uint32_t k = 1; k + 1 < face.cornerCount; ++k) {
                ++m_inputTriangles;
                const std::array<uint32_t, 3> c = {face.firstCorner, face.firstCorner + k,
                                                   face.firstCorner + k + 1};
                const std::array<uint32_t, 3> t = {input.corners[c[0]], input.corners[c[1]],
                                                   input.corners[c[2]]};
                if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2] || t[0] >= m_positions.size() ||
                    t[1] >= m_positions.size() || t[2] >= m_positions.size()) {
                    continue; // degenerate or broken: left out
                }
                m_triangles.push_back(t);
                if (m_hasUv) {
                    m_uvs.push_back({input.uvs[c[0]], input.uvs[c[1]], input.uvs[c[2]]});
                }
            }
        }
        m_triangleAlive.assign(m_triangles.size(), 1);
        m_live = m_triangles.size();
    }

    void buildAdjacency() {
        const std::size_t n = m_positions.size();
        std::vector<uint32_t> degree(n, 0);
        for (const auto& t : m_triangles) {
            for (const uint32_t v : t) {
                ++degree[v];
            }
        }
        m_vertexTriangles.resize(n);
        for (std::size_t v = 0; v < n; ++v) {
            m_vertexTriangles[v].reserve(degree[v]);
        }
        for (uint32_t t = 0; t < m_triangles.size(); ++t) {
            for (const uint32_t v : m_triangles[t]) {
                m_vertexTriangles[v].push_back(t);
            }
        }
        m_vertexAlive.assign(n, 0);
        for (std::size_t v = 0; v < n; ++v) {
            m_vertexAlive[v] = degree[v] > 0 ? 1 : 0;
        }
    }

    int corner(uint32_t t, uint32_t v) const {
        const auto& tri = m_triangles[t];
        return tri[0] == v ? 0 : tri[1] == v ? 1 : tri[2] == v ? 2 : -1;
    }

    DVec normalOf(const std::array<uint32_t, 3>& t) const {
        const DVec p0 = toD(m_positions[t[0]]);
        return crossD(sub(toD(m_positions[t[1]]), p0), sub(toD(m_positions[t[2]]), p0));
    }

    // Kinds, chains and quadrics.
    void classify() {
        const std::size_t n = m_positions.size();
        m_quadrics.assign(n, Quadric{});
        m_kind.assign(n, Kind::Locked);
        m_chain.assign(n, {kNone, kNone});
        for (const auto& t : m_triangles) {
            const DVec normal = normalOf(t);
            const double twiceArea = lengthD(normal);
            if (twiceArea <= 0.0) {
                continue;
            }
            const DVec u = {normal.x / twiceArea, normal.y / twiceArea, normal.z / twiceArea};
            const double d = -dotD(u, toD(m_positions[t[0]]));
            for (const uint32_t v : t) {
                m_quadrics[v].addPlane(u.x, u.y, u.z, d, 0.5 * twiceArea);
            }
        }
        struct Spoke {
            uint32_t w;
            uint32_t count;
            uint32_t t0;
            uint32_t t1;
            int forward; // triangles that run u -> w
        };
        std::vector<Spoke> spokes;
        std::vector<uint32_t> parent;
        for (uint32_t u = 0; u < n; ++u) {
            if (!m_vertexAlive[u]) {
                continue;
            }
            spokes.clear();
            const std::vector<uint32_t>& around = m_vertexTriangles[u];
            for (const uint32_t t : around) {
                const int c = corner(t, u);
                const uint32_t next = m_triangles[t][(c + 1) % 3];
                const uint32_t prev = m_triangles[t][(c + 2) % 3];
                for (const auto& [w, forward] : {std::pair{next, 1}, std::pair{prev, 0}}) {
                    auto it =
                        std::find_if(spokes.begin(), spokes.end(), [w](const Spoke& s) { return s.w == w; });
                    if (it == spokes.end()) {
                        spokes.push_back({w, 1, t, kNone, forward});
                    } else {
                        if (it->count == 1) {
                            it->t1 = t;
                        }
                        ++it->count;
                        it->forward += forward;
                    }
                }
            }
            // One fan of triangles around u (not two cones touching at it).
            parent.resize(around.size());
            for (uint32_t i = 0; i < around.size(); ++i) {
                parent[i] = i;
            }
            const auto find = [&](uint32_t i) {
                while (parent[i] != i) {
                    i = parent[i] = parent[parent[i]];
                }
                return i;
            };
            const auto local = [&](uint32_t t) {
                return static_cast<uint32_t>(std::find(around.begin(), around.end(), t) - around.begin());
            };
            bool manifold = true;
            uint8_t types = 0;
            uint32_t chainEnds[2] = {kNone, kNone};
            uint32_t constrained = 0;
            for (const Spoke& s : spokes) {
                if (s.count > 2 || (s.count == 2 && s.forward != 1)) {
                    manifold = false; // a non-manifold or inconsistently wound edge
                    continue;
                }
                uint8_t type = 0;
                if (s.count == 1) {
                    type = kBorder;
                } else {
                    parent[find(local(s.t0))] = find(local(s.t1));
                    if (m_hasUv && isSeam(u, s.w, s.t0, s.t1)) {
                        type = kSeam;
                    } else if (m_options.keepFreezeBorder && !m_freeze.empty() &&
                               (m_freeze[u] >= 0.5f) != (m_freeze[s.w] >= 0.5f)) {
                        type = kFreezeBorder;
                    }
                }
                if (type == 0) {
                    continue;
                }
                types |= type;
                if (constrained < 2) {
                    chainEnds[constrained] = s.w;
                }
                ++constrained;
                if (u < s.w) {
                    addChainPlanes(u, s.w, s.t0, s.t1);
                }
            }
            uint32_t fans = 0;
            for (uint32_t i = 0; i < around.size(); ++i) {
                fans += find(i) == i ? 1 : 0;
            }
            if (!manifold || fans != 1) {
                continue; // Locked
            }
            if (constrained == 0) {
                m_kind[u] = Kind::Free;
            } else if (constrained == 2 && (types & (types - 1)) == 0 && chainEnds[0] != chainEnds[1] &&
                       straight(chainEnds[0], u, chainEnds[1])) {
                m_kind[u] = Kind::Chain;
                m_chain[u] = {chainEnds[0], chainEnds[1]};
            }
        }
    }

    // Whether the chain a - u - b turns by at most 45 degrees at u.
    bool straight(uint32_t a, uint32_t u, uint32_t b) const {
        const DVec in = sub(toD(m_positions[u]), toD(m_positions[a]));
        const DVec out = sub(toD(m_positions[b]), toD(m_positions[u]));
        const double li = lengthD(in);
        const double lo = lengthD(out);
        return li > 0.0 && lo > 0.0 && dotD(in, out) >= kMinChainCos * li * lo;
    }

    bool isSeam(uint32_t u, uint32_t w, uint32_t t0, uint32_t t1) const {
        return !sameBits(m_uvs[t0][corner(t0, u)], m_uvs[t1][corner(t1, u)]) ||
               !sameBits(m_uvs[t0][corner(t0, w)], m_uvs[t1][corner(t1, w)]);
    }

    void addChainPlanes(uint32_t a, uint32_t b, uint32_t t0, uint32_t t1) {
        const DVec pa = toD(m_positions[a]);
        const DVec edge = sub(toD(m_positions[b]), pa);
        const double weight = kChainWeight * dotD(edge, edge);
        for (const uint32_t t : {t0, t1}) {
            if (t == kNone) {
                continue;
            }
            const DVec m = crossD(edge, normalOf(m_triangles[t]));
            const double len = lengthD(m);
            if (len <= 0.0) {
                continue;
            }
            const DVec unit = {m.x / len, m.y / len, m.z / len};
            const double d = -dotD(unit, pa);
            m_quadrics[a].addPlane(unit.x, unit.y, unit.z, d, weight);
            m_quadrics[b].addPlane(unit.x, unit.y, unit.z, d, weight);
        }
    }

    // The vertices u may move onto, by kind.
    void targetsOf(uint32_t u, std::vector<uint32_t>& out) const {
        out.clear();
        if (m_kind[u] == Kind::Chain) {
            for (const uint32_t w : m_chain[u]) {
                if (w != kNone && m_vertexAlive[w]) {
                    out.push_back(w);
                }
            }
            return;
        }
        if (m_kind[u] != Kind::Free) {
            return;
        }
        neighbours(u, out);
    }

    void neighbours(uint32_t u, std::vector<uint32_t>& out) const {
        out.clear();
        for (const uint32_t t : m_vertexTriangles[u]) {
            for (const uint32_t w : m_triangles[t]) {
                if (w != u) {
                    out.push_back(w);
                }
            }
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }

    double cost(uint32_t u, uint32_t v) const { return m_quadrics[u].meanSquared(m_positions[v]); }

    // The cheapest move of every vertex that may move (in parallel: read-only).
    void costMoves() {
        const std::size_t n = m_positions.size();
        m_bestTarget.assign(n, kNone);
        m_bestCost.assign(n, 0.0);
        parallelFor(n, 16384, [this](std::size_t begin, std::size_t end) {
            std::vector<uint32_t> targets;
            for (std::size_t i = begin; i < end; ++i) {
                const auto u = static_cast<uint32_t>(i);
                if (!m_vertexAlive[u] || m_kind[u] == Kind::Locked) {
                    continue;
                }
                targetsOf(u, targets);
                for (const uint32_t v : targets) { // ascending: the first of equal costs wins
                    const double c = cost(u, v);
                    if (m_bestTarget[u] == kNone || c < m_bestCost[u]) {
                        m_bestCost[u] = c;
                        m_bestTarget[u] = v;
                    }
                }
            }
        });
    }

    // One pass (see run()). Returns the moves made.
    uint64_t pass(uint64_t target, double maxCost, bool widen, DecimateResult& result) {
        costMoves();
        m_candidates.clear();
        for (uint32_t u = 0; u < m_positions.size(); ++u) {
            if (m_bestTarget[u] != kNone) {
                m_candidates.push_back({m_bestCost[u], u, m_bestTarget[u]});
            }
        }
        m_limitedByError = false;
        if (m_candidates.empty()) {
            return 0;
        }
        std::sort(m_candidates.begin(), m_candidates.end(), cheaper);
        // This pass takes moves up to the cost of the one that would reach the target were
        // every move possible; widened, any.
        const uint64_t needed = (m_live - target + 1) / 2;
        double limit = widen ? std::numeric_limits<double>::infinity()
                             : m_candidates[std::min<std::size_t>(m_candidates.size() - 1, needed)].cost;
        limit = std::min(limit, maxCost);
        m_touched.assign(m_positions.size(), 0);
        uint64_t moved = 0;
        for (const Candidate& candidate : m_candidates) {
            if (m_live <= target) {
                break;
            }
            if (candidate.cost > limit) {
                m_limitedByError = candidate.cost > maxCost;
                break;
            }
            if ((moved & 1023) == 0 && m_options.cancel != nullptr &&
                m_options.cancel->load(std::memory_order_relaxed)) {
                result.cancelled = true;
                return moved;
            }
            const uint32_t u = candidate.u;
            if (m_touched[u]) {
                continue;
            }
            double taken = candidate.cost;
            bool allowed = !m_touched[candidate.v] && plan(u, candidate.v, m_step);
            if (!allowed) {
                // Its cheapest move is refused: its next cheapest allowed one, within the limit.
                targetsOf(u, m_targets);
                m_order.clear();
                for (const uint32_t v : m_targets) {
                    if (v != candidate.v && !m_touched[v]) {
                        m_order.emplace_back(cost(u, v), v);
                    }
                }
                std::sort(m_order.begin(), m_order.end());
                for (const auto& [c, v] : m_order) {
                    if (c > limit) {
                        break;
                    }
                    if (plan(u, v, m_step)) {
                        taken = c;
                        allowed = true;
                        break;
                    }
                }
            }
            if (!allowed) {
                continue;
            }
            // Both ends wait for the next pass: u is gone, and v's quadric has grown, so the
            // costs computed at the pass's start would be stale for moves to or from it. Every
            // other cost is still exact; whether a move is allowed is checked when it is taken.
            m_touched[u] = 1;
            m_touched[m_step.v] = 1;
            apply(m_step, taken);
            ++moved;
        }
        return moved;
    }

    // Whether u -> v is allowed, and what it changes.
    bool plan(uint32_t u, uint32_t v, Plan& out) {
        out.u = u;
        out.v = v;
        out.removed.clear();
        out.moved.clear();
        out.movedUv.clear();
        if (!m_vertexAlive[u] || !m_vertexAlive[v] || u == v) {
            return false;
        }
        if (m_kind[u] == Kind::Chain && m_chain[u][0] != v && m_chain[u][1] != v) {
            return false;
        }
        for (const uint32_t t : m_vertexTriangles[u]) {
            (corner(t, v) >= 0 ? out.removed : out.moved).push_back(t);
        }
        const std::size_t shared = out.removed.size();
        if (shared == 0 || shared > 2 || out.moved.empty() || (m_kind[u] == Kind::Free && shared != 2)) {
            return false;
        }
        // The link condition: the ends share only the vertices opposite the edge.
        neighbours(u, m_nu);
        neighbours(v, m_nv);
        m_common.clear();
        std::set_intersection(m_nu.begin(), m_nu.end(), m_nv.begin(), m_nv.end(),
                              std::back_inserter(m_common));
        if (m_common.size() != shared) {
            return false;
        }
        for (const uint32_t t : out.removed) {
            const auto& tri = m_triangles[t];
            uint32_t opposite = kNone;
            for (const uint32_t w : tri) {
                opposite = w != u && w != v ? w : opposite;
            }
            if (!std::binary_search(m_common.begin(), m_common.end(), opposite)) {
                return false;
            }
        }
        for (const uint32_t t : out.moved) {
            std::array<uint32_t, 3> after = m_triangles[t];
            const int c = corner(t, u);
            after[c] = v;
            // A triangle that exists already (two ends of the moved one both opposite).
            const uint32_t a = after[(c + 1) % 3];
            const uint32_t b = after[(c + 2) % 3];
            if (std::binary_search(m_common.begin(), m_common.end(), a) &&
                std::binary_search(m_common.begin(), m_common.end(), b)) {
                for (const uint32_t s : m_vertexTriangles[v]) {
                    if (corner(s, a) >= 0 && corner(s, b) >= 0) {
                        return false;
                    }
                }
            }
            const DVec before = normalOf(m_triangles[t]);
            const DVec now = normalOf(after);
            const double lb = lengthD(before);
            const double ln = lengthD(now);
            if (ln <= 0.0 || (lb > 0.0 && dotD(before, now) < kMinNormalCos * lb * ln)) {
                return false;
            }
        }
        if (m_hasUv) {
            // v's UV in each chart of u: from the removed triangles, where both have one.
            for (const uint32_t t : out.moved) {
                const Vec2 uvU = m_uvs[t][corner(t, u)];
                bool found = false;
                for (const uint32_t r : out.removed) {
                    if (sameBits(m_uvs[r][corner(r, u)], uvU)) {
                        out.movedUv.push_back(m_uvs[r][corner(r, v)]);
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    return false;
                }
            }
        }
        return true;
    }

    void dropTriangle(uint32_t t, uint32_t keepFrom) {
        m_triangleAlive[t] = 0;
        --m_live;
        for (const uint32_t w : m_triangles[t]) {
            if (w == keepFrom) {
                continue;
            }
            std::vector<uint32_t>& list = m_vertexTriangles[w];
            list.erase(std::find(list.begin(), list.end(), t));
        }
    }

    void replaceInChain(uint32_t w, uint32_t from, uint32_t to) {
        if (m_kind[w] != Kind::Chain) {
            return;
        }
        for (uint32_t& e : m_chain[w]) {
            e = e == from ? to : e;
        }
        if (m_chain[w][0] == m_chain[w][1]) {
            m_kind[w] = Kind::Locked; // a chain of two edges closed on itself
        }
    }

    void apply(const Plan& p, double costTaken) {
        const uint32_t u = p.u;
        const uint32_t v = p.v;
        for (const uint32_t t : p.removed) {
            dropTriangle(t, u);
        }
        for (std::size_t i = 0; i < p.moved.size(); ++i) {
            const uint32_t t = p.moved[i];
            const int c = corner(t, u);
            m_triangles[t][c] = v;
            if (m_hasUv) {
                m_uvs[t][c] = p.movedUv[i];
            }
            m_vertexTriangles[v].push_back(t);
        }
        m_vertexTriangles[u].clear();
        m_vertexTriangles[u].shrink_to_fit();
        m_vertexAlive[u] = 0;
        m_quadrics[v] += m_quadrics[u];
        if (m_kind[u] == Kind::Chain) {
            const uint32_t other = m_chain[u][0] == v ? m_chain[u][1] : m_chain[u][0];
            replaceInChain(v, u, other);
            replaceInChain(other, u, v);
        }
        m_largest = std::max(m_largest, costTaken);
    }

    void output(DecimateResult& result) const {
        std::vector<uint32_t> index(m_positions.size(), kNone);
        Mesh& mesh = result.mesh;
        for (uint32_t v = 0; v < m_positions.size(); ++v) {
            if (m_vertexAlive[v]) {
                index[v] = static_cast<uint32_t>(mesh.positions.size());
                mesh.positions.push_back(m_positions[v]);
                result.sourceVertex.push_back(v);
                if (!m_freeze.empty()) {
                    mesh.freeze.push_back(m_freeze[v]);
                }
            }
        }
        mesh.faces.reserve(m_live);
        mesh.corners.reserve(3 * m_live);
        for (uint32_t t = 0; t < m_triangles.size(); ++t) {
            if (!m_triangleAlive[t]) {
                continue;
            }
            const auto& tri = m_triangles[t];
            mesh.addFace({index[tri[0]], index[tri[1]], index[tri[2]]});
            if (m_hasUv) {
                mesh.uvs.insert(mesh.uvs.end(), m_uvs[t].begin(), m_uvs[t].end());
            }
        }
        result.largestError = std::sqrt(m_largest);
    }

    const DecimateOptions& m_options;
    std::vector<Vec3> m_positions;
    std::vector<float> m_freeze;
    bool m_hasUv = false;
    uint64_t m_inputTriangles = 0;
    std::vector<std::array<uint32_t, 3>> m_triangles;
    std::vector<std::array<Vec2, 3>> m_uvs;
    std::vector<uint8_t> m_triangleAlive;
    uint64_t m_live = 0;
    std::vector<std::vector<uint32_t>> m_vertexTriangles;
    std::vector<uint8_t> m_vertexAlive;
    std::vector<Quadric> m_quadrics;
    std::vector<Kind> m_kind;
    std::vector<std::array<uint32_t, 2>> m_chain;
    double m_largest = 0.0;
    // A pass's moves and scratch, kept to avoid allocating per collapse.
    std::vector<uint32_t> m_bestTarget;
    std::vector<double> m_bestCost;
    std::vector<Candidate> m_candidates;
    std::vector<uint8_t> m_touched;
    bool m_limitedByError = false; // the last pass stopped at DecimateOptions::maxError
    Plan m_step;
    std::vector<std::pair<double, uint32_t>> m_order;
    std::vector<uint32_t> m_targets, m_nu, m_nv, m_common, m_around;
};

} // namespace

uint64_t triangleCount(const Mesh& mesh) {
    uint64_t count = 0;
    for (const Face& face : mesh.faces) {
        count += face.cornerCount >= 3 ? face.cornerCount - 2 : 0;
    }
    return count;
}

DecimateResult decimate(const Mesh& input, const DecimateOptions& options) {
    try {
        Decimator decimator(input, options);
        return decimator.run();
    } catch (const std::bad_alloc&) {
        DecimateResult result;
        result.error = "out of memory";
        return result;
    } catch (const std::exception& e) {
        DecimateResult result;
        result.error = e.what();
        return result;
    }
}

} // namespace cumadh::remesh
