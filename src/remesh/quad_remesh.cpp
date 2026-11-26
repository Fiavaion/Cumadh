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

// Guide curves (FieldConstraints::guides, guide_field.h) on the hierarchy's finest level, in
// two passes, as Instant Meshes constrains its strokes. The hard pass, before the constraints
// are carried up, sets weight 1 on every vertex within the band: QuadriFlow carries a
// constrained vertex's direction to the coarser levels, so the coarse fields turn with the
// curves too. The soft pass, after, eases the vertices between the band and the reach
// toward the curve with guideWeight (carried up, those weights would turn hard: QuadriFlow
// makes every carried weight 1). A vertex a constraint already holds as firmly (an open or
// frozen border) keeps it. QuadriFlow's coordinates are the normalised ones (world =
// normalised * scale + offset). Tried and rejected (ADR-026): the same per-level weights on
// every level (coarse vertices far from a loop get its tangent: worse quads), position (line)
// constraints on the band (no better), a wider band or reach (worse alignment).
void constrainToGuides(qflow::Hierarchy& h, const FieldConstraints& constraints, double scale,
                       const Eigen::Vector3d& offset, bool hard) {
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
    const GuideField field(curves, hard ? band : reach);
    for (Eigen::Index i = 0; i < h.mV[0].cols(); ++i) {
        const Eigen::Vector3d v = h.mV[0].col(i);
        const GuideField::Nearest closest =
            field.nearest({static_cast<float>(v.x()), static_cast<float>(v.y()), static_cast<float>(v.z())});
        if (!closest.found) {
            continue;
        }
        const double weight = hard ? 1.0 : guideWeight(closest.distance, band, reach);
        if (weight <= h.mCQw[0][i]) {
            continue;
        }
        const Eigen::Vector3d n = h.mN[0].col(i);
        Eigen::Vector3d q(closest.tangent.x, closest.tangent.y, closest.tangent.z);
        q -= n * n.dot(q);
        if (q.squaredNorm() > 1e-12) {
            h.mCQ[0].col(i) = q.normalized();
            h.mCQw[0][i] = weight;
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
    const bool guided = !input.constraints.guides.empty() && input.constraints.guideReach > 0.0f;
    if (guided) {
        constrainToGuides(h, input.constraints, scale, offset, true);
    }
    h.propagateConstraints();
    if (guided) {
        constrainToGuides(h, input.constraints, scale, offset, false);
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
    qflow::Optimizer::optimize_positions(h, field->flag_adaptive_scale);
    field->ComputePositionSingularities();
    control.report(0.5);
    if (cancelled()) {
        return out;
    }
    // With adaptive density the final position pass must keep the scale field's sizes too
    // (QuadriFlow's main.cpp leaves it at 0, which evens the quads out again).
    field->ComputeIndexMap(input.adaptive ? 1 : 0);
    control.report(1.0);

    // Back to world space.
    out.mesh.positions.reserve(field->O_compact.size());
    for (const Eigen::Vector3d& o : field->O_compact) {
        const Eigen::Vector3d p = o * scale + offset;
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
