#include "remesh/quad_remesh.h"

#include "remesh/guide_field.h"

// QuadriFlow (third_party/quadriflow). Only this file includes it.
#include <optimizer.hpp>
#include <parametrizer.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <memory>
#include <new>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cumadh::remesh {
namespace {

constexpr uint32_t kNoEdge = 0xffffffffu;

uint64_t edgeKey(uint32_t a, uint32_t b) {
    if (a > b) {
        std::swap(a, b);
    }
    return (static_cast<uint64_t>(a) << 32) | b;
}

// Whether an edge of QuadriFlow's mesh (after Initialize split long edges) lies along a
// feature edge of the input. An input vertex lies on the feature edges it ends; a split
// vertex on the feature edge its two parents both lie on (it is their midpoint), and on no
// other: a split vertex is inside an input edge or face, and an input edge's interior
// meets no other edge.
class FeatureEdges {
  public:
    FeatureEdges(const std::vector<Edge>& edges, uint32_t inputVertices,
                 const std::vector<Eigen::Vector2i>& parents)
        : m_edges(edges), m_inputVertices(inputVertices), m_on(parents.size(), kNoEdge) {
        for (uint32_t e = 0; e < edges.size(); ++e) {
            m_index.emplace(edgeKey(edges[e].v0, edges[e].v1), e);
        }
        for (std::size_t i = 0; i < parents.size(); ++i) {
            const auto p = static_cast<uint32_t>(parents[i][0]);
            const auto q = static_cast<uint32_t>(parents[i][1]);
            m_on[i] = sharedEdge(p, q);
        }
    }

    bool contains(uint32_t a, uint32_t b) const { return sharedEdge(a, b) != kNoEdge; }
    // The feature edge split vertex `i` (counted from the first split vertex) lies inside,
    // or kNoEdge.
    uint32_t edgeOfSplit(std::size_t i) const { return m_on[i]; }
    const Edge& edge(uint32_t e) const { return m_edges[e]; }

  private:
    bool liesOn(uint32_t v, uint32_t e) const {
        if (v < m_inputVertices) {
            return m_edges[e].v0 == v || m_edges[e].v1 == v;
        }
        return m_on[v - m_inputVertices] == e;
    }
    // The feature edge both vertices lie on, or kNoEdge.
    uint32_t sharedEdge(uint32_t a, uint32_t b) const {
        if (a < m_inputVertices && b < m_inputVertices) {
            const auto found = m_index.find(edgeKey(a, b));
            return found != m_index.end() ? found->second : kNoEdge;
        }
        const uint32_t e = a >= m_inputVertices ? m_on[a - m_inputVertices] : m_on[b - m_inputVertices];
        return e != kNoEdge && liesOn(a, e) && liesOn(b, e) ? e : kNoEdge;
    }

    const std::vector<Edge>& m_edges;
    uint32_t m_inputVertices;
    std::unordered_map<uint64_t, uint32_t> m_index;
    std::vector<uint32_t> m_on; // per split vertex
};

// QuadriFlow's own boundary constraints (its main.cpp, "-boundary"): every open-border
// vertex keeps its place and the field follows the border.
void constrainBoundary(qflow::Hierarchy& h) {
    for (uint32_t i = 0; i < 3 * static_cast<uint32_t>(h.mF.cols()); ++i) {
        if (h.mE2E[i] != -1) {
            continue;
        }
        const int i0 = h.mF(i % 3, i / 3);
        const int i1 = h.mF((i + 1) % 3, i / 3);
        const Eigen::Vector3d p0 = h.mV[0].col(i0);
        const Eigen::Vector3d p1 = h.mV[0].col(i1);
        Eigen::Vector3d edge = p1 - p0;
        if (edge.squaredNorm() > 0) {
            edge.normalize();
            h.mCO[0].col(i0) = p0;
            h.mCO[0].col(i1) = p1;
            h.mCQ[0].col(i0) = h.mCQ[0].col(i1) = edge;
            h.mCQw[0][i0] = h.mCQw[0][i1] = h.mCOw[0][i0] = h.mCOw[0][i1] = 1.0;
        }
    }
}

// Guide curves (FieldConstraints::guides, guide_field.h; ADR-026 amended by the remesh
// rework's R5), set after the other constraints are carried up and on the finest levels of the
// hierarchy only: those whose vertices are at most kGuideLevelSpacing target quad sides apart
// (QuadriFlow's mScale is the target side in its normalised units). A coarser vertex stands
// for a wide area and, near a loop, for many curve directions at once: constrained there (as
// before R5, hard on a half-quad band carried up the whole hierarchy) the coarse field turned
// far from the curves and scattered singularities over the cheeks and the neck (Head starter:
// 96 to 150, about 60 % of the increase more than two quads from any curve). Each vertex near a
// curve is pulled along it by GuideField::steer's weight (eased from the curve out to the
// reach, the weaker of two curves crossing far from 90 degrees giving way) times
// kGuideWeight, unless a constraint already holds it as firmly (an open or frozen
// border). QuadriFlow's coordinates are the normalised ones (world = normalised * scale +
// offset). Tried and rejected before R5 (ADR-026): position (line) constraints on the band, a
// wider band or reach. Measured on the Head and Skull starters' guide cases (R5, 20 000 quads):
// levels up to 1, 2, 3 and 4 quad sides apart, a peak weight of 0.9 to 1 and a firm band of 0 to
// 0.75 quads; the mean edge angle to the curves moves between 8.8 and 15 degrees without a
// trend (QuadriFlow's integer solve), the singularities stay within 1.11 times the unguided
// case's at 3 quad sides or finer. Kept: 3 sides, weight 1 within half a quad (guideBand)
// easing to 0 at two quads: 8.9 and 8.8 degrees, 1.03 and 1.07 times the singularities.
constexpr double kGuideLevelSpacing = 3.0;
constexpr double kGuideWeight = 1.0;

void constrainToGuides(qflow::Hierarchy& h, const FieldConstraints& constraints, double scale,
                       const Eigen::Vector3d& offset) {
    std::vector<std::vector<Vec3>> curves = constraints.guides;
    for (std::vector<Vec3>& curve : curves) {
        for (Vec3& p : curve) {
            p = {static_cast<float>((p.x - offset.x()) / scale),
                 static_cast<float>((p.y - offset.y()) / scale),
                 static_cast<float>((p.z - offset.z()) / scale)};
        }
    }
    const auto band = static_cast<float>(constraints.guideBand / scale);
    const auto reach = static_cast<float>(constraints.guideReach / scale);
    const GuideField field(curves, reach);
    for (std::size_t level = 0; level < h.mV.size(); ++level) {
        const Eigen::Index count = h.mV[level].cols();
        if (count == 0 ||
            std::sqrt(h.mA[level].sum() / static_cast<double>(count)) > kGuideLevelSpacing * h.mScale) {
            break; // this level and all coarser
        }
        for (Eigen::Index i = 0; i < count; ++i) {
            const Eigen::Vector3d v = h.mV[level].col(i);
            const GuideField::Steer steer = field.steer(
                {static_cast<float>(v.x()), static_cast<float>(v.y()), static_cast<float>(v.z())}, band);
            const double weight = kGuideWeight * static_cast<double>(steer.weight);
            if (!steer.found || weight <= h.mCQw[level][i]) {
                continue;
            }
            const Eigen::Vector3d n = h.mN[level].col(i);
            Eigen::Vector3d q(steer.tangent.x, steer.tangent.y, steer.tangent.z);
            q -= n * n.dot(q);
            if (q.squaredNorm() > 1e-12) {
                h.mCQ[level].col(i) = q.normalized();
                h.mCQw[level][i] = weight;
            }
        }
    }
}

// Crease steering (2026-12-04 hand test: shards along the Head's eyelids and where the ear
// meets the head). Where the surface turns sharply across a band about as wide as a quad (an
// eyelid's rim against the eyeball, the fold behind an ear's helix: a rounded groove a few
// triangles wide, not a line of sharp edges; edges over 60 degrees found nothing long there),
// a field free to run across the crease at 45 degrees gives quads whose corners land on one
// side and the other in turn: a zigzag of faces turned into the crease, each corner on the
// surface, which no later step can open. Edges along the crease have none. So on the finest
// levels (as the guides, at most kCreaseLevelSpacing quad sides apart), each vertex whose
// normal differs from its two rings' by a root mean square over kCreaseLow (as unit vectors)
// in mostly one direction is pulled along the crease: the tangent across which the normals
// change least, from the 2x2 tensor of their differences in the tangent plane. Its weight
// eases from 0 to kCreaseWeight between kCreaseLow and kCreaseHigh, times how much one
// direction dominates beyond kCreaseAnisotropy (a dome or a saddle has none to follow).
// A vertex already held as firmly (an open or frozen border, a guide) keeps its constraint.
constexpr double kCreaseLevelSpacing = 3.0;
constexpr double kCreaseLow = 0.25;       // about 14 degrees
constexpr double kCreaseHigh = 0.6;       // about 35 degrees
constexpr double kCreaseAnisotropy = 0.5; // (largest - smallest) / (sum) of the tensor
constexpr double kCreaseWeight = 0.8;

void steerAlongCreases(qflow::Hierarchy& h) {
    for (std::size_t level = 0; level < h.mV.size(); ++level) {
        const Eigen::Index count = h.mV[level].cols();
        if (count == 0 ||
            std::sqrt(h.mA[level].sum() / static_cast<double>(count)) > kCreaseLevelSpacing * h.mScale) {
            break; // this level and all coarser
        }
        const auto& adjacency = h.mAdj[level];
        const Eigen::MatrixXd& normals = h.mN[level];
        std::vector<Eigen::Index> mark(static_cast<std::size_t>(count), -1);
        std::vector<int> ring;
        for (Eigen::Index i = 0; i < count; ++i) {
            const Eigen::Vector3d n = normals.col(i);
            if (n.squaredNorm() < 0.5 || static_cast<std::size_t>(i) >= adjacency.size()) {
                continue;
            }
            // The two rings around i.
            ring.clear();
            mark[static_cast<std::size_t>(i)] = i;
            for (const qflow::Link& first : adjacency[static_cast<std::size_t>(i)]) {
                if (mark[static_cast<std::size_t>(first.id)] != i) {
                    mark[static_cast<std::size_t>(first.id)] = i;
                    ring.push_back(first.id);
                }
            }
            const std::size_t inner = ring.size();
            for (std::size_t k = 0; k < inner; ++k) {
                for (const qflow::Link& second : adjacency[static_cast<std::size_t>(ring[k])]) {
                    if (mark[static_cast<std::size_t>(second.id)] != i) {
                        mark[static_cast<std::size_t>(second.id)] = i;
                        ring.push_back(second.id);
                    }
                }
            }
            if (ring.size() < 3) {
                continue;
            }
            const Eigen::Vector3d t1 =
                (std::abs(n.x()) < 0.9 ? Eigen::Vector3d::UnitX() : Eigen::Vector3d::UnitY())
                    .cross(n)
                    .normalized();
            const Eigen::Vector3d t2 = n.cross(t1);
            double a = 0.0, b = 0.0, c = 0.0;
            for (const int j : ring) {
                const Eigen::Vector3d d = normals.col(j) - n;
                const double u = d.dot(t1);
                const double v = d.dot(t2);
                a += u * u;
                b += u * v;
                c += v * v;
            }
            const auto size = static_cast<double>(ring.size());
            a /= size;
            b /= size;
            c /= size;
            const double rms = std::sqrt(a + c);
            const double spread = std::sqrt(0.25 * (a - c) * (a - c) + b * b);
            const double anisotropy = a + c > 0.0 ? 2.0 * spread / (a + c) : 0.0;
            const double strength =
                std::clamp((rms - kCreaseLow) / (kCreaseHigh - kCreaseLow), 0.0, 1.0) *
                std::clamp((anisotropy - kCreaseAnisotropy) / (1.0 - kCreaseAnisotropy), 0.0, 1.0);
            const double weight = kCreaseWeight * strength;
            if (weight <= 0.0 || weight <= h.mCQw[level][i]) {
                continue;
            }
            // The direction the normals change most along, then the crease: across it.
            const double angle = 0.5 * std::atan2(2.0 * b, a - c);
            const Eigen::Vector3d across = std::cos(angle) * t1 + std::sin(angle) * t2;
            h.mCQ[level].col(i) = n.cross(across).normalized();
            h.mCQw[level][i] = weight;
        }
    }
}

// The scale field's target from the wanted density (QuadRemeshInput::density): a quad's
// side goes as 1 / sqrt(density), scaled so that the density weighted by the vertices'
// areas averages 1 (the face count stays near the target), and kept within [0.35, 3]
// (QuadriFlow's scale terms stay in [0.3, 3]). A vertex Initialize added takes the mean
// of its two parents' density.
void setTargetScale(qflow::Hierarchy& h, const std::vector<float>& density,
                    const std::vector<Eigen::Vector2i>& parents) {
    const auto input = static_cast<Eigen::Index>(density.size());
    const Eigen::Index count = h.mV[0].cols();
    std::vector<double> d(static_cast<std::size_t>(count), 1.0);
    for (Eigen::Index v = 0; v < input; ++v) {
        d[static_cast<std::size_t>(v)] =
            std::max(1e-3, static_cast<double>(density[static_cast<std::size_t>(v)]));
    }
    for (std::size_t i = 0; i < parents.size(); ++i) {
        d[static_cast<std::size_t>(input) + i] =
            0.5 * (d[static_cast<std::size_t>(parents[i][0])] + d[static_cast<std::size_t>(parents[i][1])]);
    }
    double area = 0.0;
    double weighted = 0.0;
    for (Eigen::Index v = 0; v < count; ++v) {
        area += h.mA[0][v];
        weighted += h.mA[0][v] * d[static_cast<std::size_t>(v)];
    }
    const double normal = weighted > 0.0 ? area / weighted : 1.0;
    h.mTargetScale.resize(static_cast<std::size_t>(count));
    for (std::size_t v = 0; v < d.size(); ++v) {
        h.mTargetScale[v] = std::clamp(1.0 / std::sqrt(d[v] * normal), 0.35, 3.0);
    }
}

// The count draws (QuadRemeshInput::countDraws). Each ask after the first is the wanted count
// over the yield of the draws so far (the quads their lattices gave over the quads asked for,
// summed), within kDrawAskRange of the wanted count either way. An ask within kDrawSpacing
// of one already tried is moved on by kDrawSpacing per draw made: the yield does not follow
// the ask smoothly (the Hand starter: 19 800 quads asked gave 19 391, 19 700 gave 16 394),
// so a near ask is a new draw.
constexpr double kDrawAskRange = 1.5;
constexpr double kDrawSpacing = 0.01;

struct Draw {
    double ask = 0.0;
    long long quads = 0; // Parametrizer::LatticeQuads
};

double nextAsk(const std::vector<Draw>& draws, double wanted) {
    double asked = 0.0;
    double made = 0.0;
    for (const Draw& d : draws) {
        asked += d.ask;
        made += static_cast<double>(std::max(1LL, d.quads));
    }
    double ask = std::clamp(wanted * asked / made, wanted / kDrawAskRange, wanted * kDrawAskRange);
    const auto near = [&](double a) {
        return std::any_of(draws.begin(), draws.end(),
                           [&](const Draw& d) { return std::fabs(d.ask - a) < kDrawSpacing * wanted; });
    };
    for (std::size_t k = 0; k < draws.size() && near(ask); ++k) {
        ask += kDrawSpacing * wanted;
    }
    return ask;
}

QuadRemeshOutput run(const QuadRemeshInput& input, const RemeshControl& control) {
    QuadRemeshOutput out;
    const Mesh& tri = *input.triangles;
    const uint32_t vertexCount = tri.vertexCount();
    const auto cancelled = [&] {
        out.cancelled = control.cancelled();
        return out.cancelled;
    };

    auto field = std::make_unique<qflow::Parametrizer>();
    field->V.resize(3, vertexCount);
    for (uint32_t v = 0; v < vertexCount; ++v) {
        const Vec3 p = tri.positions[v];
        field->V.col(v) = Eigen::Vector3d(p.x, p.y, p.z);
    }
    field->F.resize(3, tri.faceCount());
    for (uint32_t f = 0; f < tri.faceCount(); ++f) {
        const std::span<const uint32_t> corners = tri.faceVertices(f);
        for (int k = 0; k < 3; ++k) {
            field->F(k, f) = static_cast<int>(corners[static_cast<std::size_t>(k)]);
        }
    }
    field->NormalizeMesh();
    field->flag_preserve_sharp = input.preserveSharp ? 1 : 0;
    field->flag_preserve_boundary = input.preserveBoundary ? 1 : 0;
    field->flag_adaptive_scale = input.adaptive ? 1 : 0;
    field->hierarchy.rng_seed = static_cast<int>(input.seed);
    control.report(0.02);
    if (cancelled()) {
        return out;
    }

    field->Initialize(static_cast<int>(input.targetFaces));
    control.report(0.2);
    if (cancelled()) {
        return out;
    }

    // Constraints (see the header): set on the finest level, then carried to the others.
    qflow::Hierarchy& h = field->hierarchy;
    h.clearConstraints();
    if (input.preserveBoundary) {
        constrainBoundary(h);
    }
    const double scale = field->normalize_scale;
    const Eigen::Vector3d offset = field->normalize_offset;
    for (const FieldConstraints::Direction& d : input.constraints.directions) {
        const Eigen::Vector3d q(d.direction.x, d.direction.y, d.direction.z);
        if (d.vertex < vertexCount && q.squaredNorm() > 0) {
            h.mCQ[0].col(d.vertex) = q.normalized();
            h.mCQw[0][d.vertex] = d.weight;
        }
    }
    for (const FieldConstraints::Position& c : input.constraints.positions) {
        if (c.vertex < vertexCount) {
            h.mCO[0].col(c.vertex) =
                (Eigen::Vector3d(c.position.x, c.position.y, c.position.z) - offset) / scale;
            h.mCOw[0][c.vertex] = c.weight;
        }
    }
    if (!input.constraints.featureEdges.empty()) {
        const FeatureEdges features(input.constraints.featureEdges, vertexCount, field->split_parents);
        for (uint32_t i = 0; i < 3 * static_cast<uint32_t>(h.mF.cols()); ++i) {
            const auto a = static_cast<uint32_t>(h.mF(i % 3, i / 3));
            const auto b = static_cast<uint32_t>(h.mF((i + 1) % 3, i / 3));
            if (features.contains(a, b)) {
                field->sharp_edges[i] = 1;
            }
        }
        // A vertex Initialize put inside a feature edge (the midpoint of two vertices on it,
        // in the order they were made) gets the mean of their constraints: the field along
        // the feature, held on its line. Without this only the input's vertices along a
        // feature are held, and the lattice may cross it between them.
        for (std::size_t i = 0; i < field->split_parents.size(); ++i) {
            if (features.edgeOfSplit(i) == kNoEdge) {
                continue;
            }
            const auto p = static_cast<Eigen::Index>(field->split_parents[i][0]);
            const auto q = static_cast<Eigen::Index>(field->split_parents[i][1]);
            const auto m = static_cast<Eigen::Index>(vertexCount + i);
            if (h.mCQw[0][p] > 0 && h.mCQw[0][q] > 0) {
                const Eigen::Vector3d a = h.mCQ[0].col(p);
                Eigen::Vector3d b = h.mCQ[0].col(q);
                if (a.dot(b) < 0) {
                    b = -b; // a direction field: either sign is the same direction
                }
                if ((a + b).squaredNorm() > 0) {
                    h.mCQ[0].col(m) = (a + b).normalized();
                    h.mCQw[0][m] = std::min(h.mCQw[0][p], h.mCQw[0][q]);
                }
            }
            if (h.mCOw[0][p] > 0 && h.mCOw[0][q] > 0) {
                h.mCO[0].col(m) = 0.5 * (h.mCO[0].col(p) + h.mCO[0].col(q));
                h.mCOw[0][m] = std::min(h.mCOw[0][p], h.mCOw[0][q]);
            }
        }
    }
    h.propagateConstraints();
    if (input.steerCreases && !input.preserveSharp) {
        steerAlongCreases(h);
    }
    if (!input.constraints.guides.empty() && input.constraints.guideReach > 0.0f) {
        constrainToGuides(h, input.constraints, scale, offset);
    }

    qflow::Optimizer::optimize_orientations(h);
    field->ComputeOrientationSingularities();
    control.report(0.3);
    if (cancelled()) {
        return out;
    }
    if (field->flag_adaptive_scale == 1) {
        field->EstimateSlope();
        if (input.density.size() == vertexCount) {
            setTargetScale(h, input.density, field->split_parents);
        }
    }
    qflow::Optimizer::optimize_scale(h, field->rho, field->flag_adaptive_scale);
    field->flag_adaptive_scale = 1; // as QuadriFlow's main.cpp: positions use the scale from here on
    control.report(0.35);
    if (cancelled()) {
        return out;
    }
    // The position field and the integer solve, at each count draw's ask (see the header):
    // the quad side goes as 1 / sqrt(ask), every draw from the same starting positions.
    const double wanted = input.wantedFaces > 0 ? input.wantedFaces : input.targetFaces;
    const uint32_t drawLimit = std::max(1u, input.countDraws);
    const double baseScale = h.mScale;
    const std::vector<Eigen::MatrixXd> startPositions = drawLimit > 1 ? h.mO : std::vector<Eigen::MatrixXd>{};
    std::vector<Draw> draws;
    std::size_t best = 0;
    const auto solve = [&](double ask) {
        if (!startPositions.empty()) {
            h.mO = startPositions;
        }
        h.mScale = baseScale * std::sqrt(static_cast<double>(input.targetFaces) / ask);
        qflow::Optimizer::optimize_positions(h, field->flag_adaptive_scale);
        field->ComputePositionSingularities();
        return field->ComputeIndexMapFlow();
    };
    const auto off = [&](const Draw& d) { return std::fabs(static_cast<double>(d.quads) - wanted); };
    double ask = input.targetFaces;
    for (uint32_t k = 0; k < drawLimit; ++k) {
        draws.push_back({ask, solve(ask)});
        if (off(draws.back()) < off(draws[best])) {
            best = draws.size() - 1;
        }
        control.report(0.35 + 0.15 * static_cast<double>(k + 1) / drawLimit);
        if (cancelled()) {
            return out;
        }
        if (off(draws[best]) <= input.countTolerance * wanted) {
            break;
        }
        ask = nextAsk(draws, wanted);
    }
    if (best + 1 != draws.size()) {
        solve(draws[best].ask); // the closest again: the same positions, the same solve
    }
    out.draws = static_cast<uint32_t>(draws.size() + (best + 1 != draws.size() ? 1 : 0));
    control.report(0.5);
    if (cancelled()) {
        return out;
    }
    // With adaptive density the final position pass must keep the scale field's sizes too
    // (QuadriFlow's main.cpp leaves it at 0, which evens the quads out again).
    field->ComputeIndexMapExtract(input.adaptive ? 1 : 0);
    control.report(1.0);

    // Back to world space. A position that is not a finite number fails the run: on the Head
    // starter, seed 2 asked for 19 713 quads (a count-corrected retry, remesh_piece.cpp) gave
    // every vertex as NaN, and the run went on to keep it and hang the measuring.
    out.mesh.positions.reserve(field->O_compact.size());
    for (const Eigen::Vector3d& o : field->O_compact) {
        const Eigen::Vector3d p = o * scale + offset;
        if (!p.allFinite()) {
            out.mesh = {};
            out.error = "the remesher's solution was not a valid surface (try another target)";
            return out;
        }
        out.mesh.positions.push_back(
            {static_cast<float>(p.x()), static_cast<float>(p.y()), static_cast<float>(p.z())});
    }
    out.mesh.faces.reserve(field->F_compact.size());
    out.mesh.corners.reserve(4 * field->F_compact.size());
    for (const Eigen::Vector4i& quad : field->F_compact) {
        out.mesh.addFace({static_cast<uint32_t>(quad[0]), static_cast<uint32_t>(quad[1]),
                          static_cast<uint32_t>(quad[2]), static_cast<uint32_t>(quad[3])});
    }
    out.ok = true;
    return out;
}

} // namespace

QuadRemeshOutput quadRemesh(const QuadRemeshInput& input, const RemeshControl& control) {
    const auto start = std::chrono::steady_clock::now();
    QuadRemeshOutput out;
    if (input.triangles == nullptr || input.triangles->faceCount() == 0) {
        out.error = "there is no surface to remesh";
        return out;
    }
    try {
        out = run(input, control);
    } catch (const std::bad_alloc&) {
        out = {};
        out.error = "out of memory";
    } catch (const std::exception& e) {
        out = {};
        out.error = e.what();
    }
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return out;
}

} // namespace cumadh::remesh
