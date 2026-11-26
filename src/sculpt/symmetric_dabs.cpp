#include "sculpt/symmetric_dabs.h"

#include "core/mesh/mesh.h"
#include "core/mesh/topological_mirror.h"
#include "core/multires/mirror_levels.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"
#include "core/undo/stroke_delta.h"
#include "sculpt/dab_alpha.h"
#include "sculpt/dab_region.h"
#include "sculpt/falloff_curve.h"
#include "sculpt/stroke_engine.h"
#include "sculpt/stroke_sampler.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace cumadh::sculpt {
namespace {

// The stroke cross-section's samples (SymmetricDabs::measureSection), over 0 to 1 radius.
constexpr std::size_t kSectionSamples = 65;
// Steps along each line of the cross-section's integral.
constexpr int kSectionSteps = 128;

// Normal, tangent and side axis of a triangle; false if it is degenerate. `flip`
// negates the normal: a mirrored triangle winds the other way, so its geometric normal
// points inward.
bool triangleFrame(Vec3 a, Vec3 b, Vec3 c, bool flip, std::array<Vec3, 3>& frame) {
    Vec3 n = normalize(cross(b - a, c - a));
    const Vec3 edge = b - a;
    const Vec3 t = normalize(edge - n * dot(edge, n));
    if (dot(n, n) == 0.0f || dot(t, t) == 0.0f) {
        return false;
    }
    if (flip) {
        n = -n;
    }
    frame = {n, t, cross(n, t)};
    return true;
}

} // namespace

void SymmetricDabs::measureSection(const FalloffLut& falloff) {
    // H(x): the falloff summed along the line x radii from the centre, the height a straight
    // stroke of the brush leaves x radii to its side (in units of the dab's radius).
    m_section.assign(kSectionSamples, 0.0f);
    m_sectionPeak = 0.0f;
    for (std::size_t i = 0; i < kSectionSamples; ++i) {
        const double x = static_cast<double>(i) / static_cast<double>(kSectionSamples - 1);
        const double half = std::sqrt(std::max(0.0, 1.0 - x * x));
        const double step = 2.0 * half / kSectionSteps;
        double sum = 0.0;
        for (int k = 0; k < kSectionSteps; ++k) {
            const double t = -half + (k + 0.5) * step;
            sum += falloff.sample(static_cast<float>(std::sqrt(x * x + t * t)));
        }
        m_section[i] = static_cast<float>(sum * step);
        m_sectionPeak = std::fmax(m_sectionPeak, m_section[i]);
    }
}

float SymmetricDabs::overlapOf(Vec3 centre, Vec3 mirrorCentre, float radius) const {
    // How far the two copies' strokes run into each other: 2 H(d) / H_peak - 1 for copies d
    // from the mirror (half their distance), clamped to [0, 1]. 1 when they are one dab on
    // the mirror; 0 from where each copy's stroke is down to half its height at the mirror,
    // so its ridge stands on its own. With each copy bringing 1 / (1 + overlap), the ridge a
    // straight stroke beside the mirror leaves is as high as the stroke alone (within a few
    // per cent for every falloff preset), with no dip at the mirror.
    if (!(radius > 0.0f) || !(m_sectionPeak > 0.0f)) {
        return 0.0f;
    }
    const float u = 0.5f * length(mirrorCentre - centre) / radius;
    if (!(u < 1.0f)) {
        return 0.0f;
    }
    const float at = u * static_cast<float>(kSectionSamples - 1);
    const auto i = static_cast<std::size_t>(at);
    const float f = at - static_cast<float>(i);
    const float height = m_section[i] + (m_section[std::min(i + 1, kSectionSamples - 1)] - m_section[i]) * f;
    return std::clamp(2.0f * height / m_sectionPeak - 1.0f, 0.0f, 1.0f);
}

bool SymmetricDabs::begin(const MultiresMesh& mesh, std::size_t level, std::string& error) {
    if (m_symmetry.mode != SymmetryMode::Tangent && m_symmetry.mode != SymmetryMode::Topological) {
        return m_symmetry.active();
    }
    if (!m_symmetry.topology) {
        error = "no topological mirror has been found for this object";
        return false;
    }
    m_map = m_symmetry.topology->forLevel(mesh, level, &error);
    return m_map != nullptr;
}

bool SymmetricDabs::carriesStencil(const DabContext& context) const {
    return m_symmetry.mode == SymmetryMode::Topological && context.alpha != nullptr &&
           context.alpha->stencilOn();
}

bool SymmetricDabs::mirrorsDabs() const {
    return m_symmetry.mode == SymmetryMode::World || m_symmetry.mode == SymmetryMode::Local ||
           m_symmetry.mode == SymmetryMode::Tangent;
}

Vec3 SymmetricDabs::mirrorVector(Vec3 v) const {
    if (m_symmetry.mode == SymmetryMode::World || m_symmetry.mode == SymmetryMode::Local) {
        return m_symmetry.plane.reflectVector(v);
    }
    // The coefficients in the hit's frame, the side axis negated, in the mirror frame.
    const std::array<Vec3, 3>& f = m_frames.from;
    const std::array<Vec3, 3>& t = m_frames.to;
    return t[0] * dot(v, f[0]) + t[1] * dot(v, f[1]) - t[2] * dot(v, f[2]);
}

SymmetricDabs::FramePair SymmetricDabs::framesFor(const MultiresMesh& mesh, std::size_t level,
                                                  const RayHit& hit, Vec3* mirrorCentre) const {
    FramePair frames;
    const Mesh& m = mesh.level(level);
    std::array<Vec3, 3> p{};
    std::array<Vec3, 3> q{};
    for (std::size_t i = 0; i < 3; ++i) {
        const uint32_t partner = m_map->mirrorOf(hit.triangle[i]);
        if (partner == MirrorMap::kNone) {
            return frames; // the hit's piece has no mirror
        }
        p[i] = m.positions[hit.triangle[i]];
        q[i] = m.positions[partner];
    }
    frames.valid = triangleFrame(p[0], p[1], p[2], false, frames.from) &&
                   triangleFrame(q[0], q[1], q[2], true, frames.to);
    // The same barycentric weights on the mirror triangle.
    *mirrorCentre = q[0] * hit.barycentric.x + q[1] * hit.barycentric.y + q[2] * hit.barycentric.z;
    return frames;
}

void SymmetricDabs::gatherInto(DabContext& context, Copy& copy, Vec3 centre, float radius, float strength,
                               bool latch) {
    m_gathered.clear();
    context.mesh.gather(centre, radius, m_gathered);
    copy.vertices.clear();
    copy.weights.clear();
    copy.latched.clear();
    const Mesh& level = context.mesh.level(context.level);
    for (const GatherHit& g : m_gathered) {
        copy.vertices.push_back(g.vertex);
        // ARCHITECTURE §2.3: each copy's vertices weighed by their own freeze.
        copy.weights.push_back(context.falloff.sample(g.distance / radius) * strength *
                               unfrozen(level, g.vertex));
        if (latch) {
            copy.latched.push_back(level.positions[g.vertex]);
        }
    }
    if (latch) { // as StrokeEngine::latch: the latched set's normal, taken once
        context.region.scan(level, *context.mesh.levelBvh(context.level), copy.vertices, false);
        copy.latchedNormal = context.region.averageNormal();
        applyAlpha(context, copy, copy.latchedNormal, Vec3{});
    }
}

void SymmetricDabs::applyAlpha(DabContext& context, Copy& copy, Vec3 normal, Vec3 direction) {
    if (context.alpha == nullptr) {
        return;
    }
    if (&copy == &m_mirror) {
        const StampDabFrame& primary = context.alpha->stampFrame();
        context.alpha->placeMirror(copy.world.centre, mirrorVector(primary.axisU),
                                   mirrorVector(primary.axisV));
    } else {
        context.alpha->place(StampDabGeometry{copy.world.centre, copy.world.radius, normal, direction,
                                              context.camera.right(), context.camera.up()},
                             context.viewport);
    }
    if (&copy == &m_primary && carriesStencil(context)) {
        copy.beforeStencil.resize(copy.weights.size());
        context.alpha->modulate(context.mesh.level(context.level), copy.vertices, copy.weights,
                                copy.beforeStencil);
    } else {
        context.alpha->modulate(context.mesh.level(context.level), copy.vertices, copy.weights);
    }
}

void SymmetricDabs::runBrush(DabContext& context, Copy& copy, Vec3 travel) {
    copy.proposed.resize(copy.vertices.size());
    if (copy.vertices.empty()) {
        if (&copy == &m_primary && !context.op.latchesVertices()) {
            applyAlpha(context, copy, Vec3{}, Vec3{}); // still placed: the mirror copy mirrors it
        }
        return;
    }
    // As StrokeEngine::applyDab, on this copy's own side.
    const Mesh& level = context.mesh.level(context.level);
    const BrushOp& op = context.op;
    std::span<const Vec3> neighbourMean;
    std::span<const Vec3> vertexNormal;
    if (op.latchesVertices()) {
        copy.world.averageNormal = copy.latchedNormal;
    } else {
        context.region.scan(level, *context.mesh.levelBvh(context.level), copy.vertices, op.needsNeighbours(),
                            op.needsVertexNormals());
        WorldDab& world = copy.world;
        world.averageNormal = context.region.averageNormal();
        world.averagePosition = context.region.averagePosition();
        if (!copy.planeLocked) {
            copy.lockedOrigin = world.averagePosition;
            copy.lockedNormal = world.averageNormal;
            copy.planeLocked = op.locksPlane();
        }
        world.planeOrigin = op.locksPlane() ? copy.lockedOrigin : world.averagePosition;
        world.planeNormal = op.locksPlane() ? copy.lockedNormal : world.averageNormal;
        world.strokeDirection = normalize(travel - world.averageNormal * dot(travel, world.averageNormal));
        applyAlpha(context, copy, world.averageNormal, world.strokeDirection);
        neighbourMean = context.region.neighbourMean();
        vertexNormal = context.region.vertexNormal();
    }
    const BrushInput input{level,         copy.vertices, copy.weights, copy.latched,
                           neighbourMean, copy.world,    vertexNormal};
    op.apply(input, copy.proposed);
    if (&copy == &m_primary && carriesStencil(context)) { // what the partners carry
        copy.proposedBeforeStencil.resize(copy.vertices.size());
        const BrushInput unstencilled{level,         copy.vertices, copy.beforeStencil, copy.latched,
                                      neighbourMean, copy.world,    vertexNormal};
        op.apply(unstencilled, copy.proposedBeforeStencil);
    }
}

void SymmetricDabs::mirrorVertexSet(DabContext& context, bool latchNow) {
    const Mesh& level = context.mesh.level(context.level);
    const bool latching = context.op.latchesVertices();
    const bool ownStencil = carriesStencil(context);
    if (!latching || latchNow) {
        m_mirror.vertices.clear();
        m_mirror.source.clear();
        m_mirror.latched.clear();
        m_mirror.stencil.clear();
        for (std::size_t i = 0; i < m_primary.vertices.size(); ++i) {
            const uint32_t partner = m_map->mirrorOf(m_primary.vertices[i]);
            if (partner != MirrorMap::kNone) {
                m_mirror.vertices.push_back(partner);
                m_mirror.source.push_back(static_cast<uint32_t>(i));
                if (latching) {
                    m_mirror.latched.push_back(level.positions[partner]);
                }
                if (ownStencil) { // latching brushes: the stencil of the latch
                    m_mirror.stencil.push_back(context.alpha->stencilFactor(level, partner));
                }
            }
        }
    }
    // Each partner moves by the primary vertex's displacement, carried into the mirror
    // frame; latching brushes measure it from the latched positions.
    m_mirror.proposed.resize(m_mirror.vertices.size());
    m_mirror.weights.resize(m_mirror.vertices.size());
    // A brush whose move saturates (t = min(1, gain x weight)) has clamped the source's move
    // already: the partner's is the source's times the ratio of the two clamped weights, not
    // of the weights, or a partner less frozen than its source is carried past where the
    // brush would put it (TD-083). `factor` is the partner's weight over the source's; where
    // neither weight saturates it is returned as it is, so linear brushes are untouched.
    const float limit = context.op.saturationWeight();
    const auto carried = [limit](float sourceWeight, float factor) {
        const float from = std::fabs(sourceWeight);
        const float to = from * factor;
        if (from <= limit && to <= limit) {
            return factor;
        }
        return std::fmin(to, limit) / std::fmin(from, limit); // limit > 0, and from > 0 here
    };
    for (std::size_t i = 0; i < m_mirror.vertices.size(); ++i) {
        const uint32_t s = m_mirror.source[i];
        const Vec3 from = latching ? m_primary.latched[s] : level.positions[m_primary.vertices[s]];
        const Vec3 to = latching ? m_mirror.latched[i] : level.positions[m_mirror.vertices[i]];
        // The source's motion was weighed by its own mask; the partner moves by its own
        // instead (frozen_filter.h): the same mask on both sides gives a factor of exactly
        // 1, and a fully frozen source moves nothing to carry over.
        const float source = unfrozen(level, m_primary.vertices[s]);
        const float scale = source > 0.0f ? unfrozen(level, m_mirror.vertices[i]) / source : 0.0f;
        if (ownStencil) { // the displacement before the stencil, times the partner's own
            const float own = scale * m_mirror.stencil[i];
            m_mirror.proposed[i] = to + mirrorVector(m_primary.proposedBeforeStencil[s] - from) *
                                            carried(m_primary.beforeStencil[s], own);
            m_mirror.weights[i] = m_primary.beforeStencil[s] * own;
        } else {
            m_mirror.proposed[i] =
                to + mirrorVector(m_primary.proposed[s] - from) * carried(m_primary.weights[s], scale);
            m_mirror.weights[i] = m_primary.weights[s] * scale;
        }
    }
}

std::size_t SymmetricDabs::apply(DabContext& context, const Dab& dab, bool& mirrored) {
    mirrored = false;
    const Ray ray = rayThroughPixel(context.camera, dab.position, context.viewport);
    const bool latching = context.op.latchesVertices();
    WorldDab world;
    world.strength = dab.strength;
    world.invert = context.invert;
    world.viewDirection = context.camera.forward();
    // The screen direction (y down) in world units, as StrokeEngine::applyDab.
    const Vec3 travel = context.camera.right() * dab.direction.x - context.camera.up() * dab.direction.y;

    bool latchNow = false;
    if (latching && m_latched) {
        // As StrokeEngine: the cursor in the view plane through the latched point.
        const float along = dot(ray.direction, world.viewDirection);
        if (std::fabs(along) < 1e-6f) {
            return 0;
        }
        const float t = dot(m_anchor - ray.origin, world.viewDirection) / along;
        world.centre = m_anchor;
        world.grabOffset = ray.origin + ray.direction * t - m_anchor;
        m_primary.world = world;
        if (m_mirror.present) {
            m_mirror.world = world;
            m_mirror.world.centre = m_mirrorAnchor;
            m_mirror.world.grabOffset = mirrorVector(world.grabOffset);
            m_mirror.world.viewDirection = mirrorVector(world.viewDirection);
        }
    } else {
        const std::optional<RayHit> hit = context.mesh.raycast(ray);
        if (!hit) {
            return 0; // off the surface: this dab does nothing
        }
        world.centre = hit->point;
        world.radius = dab.radius * worldUnitsPerPixelAt(context.camera, hit->point, context.viewport.y);
        if (!(world.radius > 0.0f)) {
            return 0;
        }
        m_primary.world = world;
        gatherInto(context, m_primary, hit->point, world.radius, dab.strength, latching);

        Vec3 mirrorCentre;
        bool haveMirror = true;
        if (m_symmetry.mode == SymmetryMode::World || m_symmetry.mode == SymmetryMode::Local) {
            mirrorCentre = m_symmetry.plane.reflect(hit->point);
        } else {
            m_frames = framesFor(context.mesh, context.level, *hit, &mirrorCentre);
            haveMirror = m_frames.valid;
        }
        m_mirror.present = haveMirror;
        m_mirror.vertices.clear();
        // Taken at each gather; latching brushes keep the latch's for the whole stroke.
        if (m_section.empty()) {
            measureSection(context.falloff); // once per stroke: its falloff does not change
        }
        m_overlap = haveMirror ? overlapOf(hit->point, mirrorCentre, world.radius) : 0.0f;
        if (haveMirror) {
            m_mirror.world = world;
            m_mirror.world.centre = mirrorCentre;
            m_mirror.world.viewDirection = mirrorVector(world.viewDirection);
            if (mirrorsDabs()) {
                gatherInto(context, m_mirror, mirrorCentre, world.radius, dab.strength, latching);
            }
        }
        if (latching) {
            m_latched = true;
            latchNow = true;
            m_anchor = hit->point;
            m_mirrorAnchor = mirrorCentre;
        }
    }

    runBrush(context, m_primary, travel);
    if (m_mirror.present) {
        if (mirrorsDabs()) {
            runBrush(context, m_mirror, mirrorVector(travel));
        } else {
            mirrorVertexSet(context, latchNow);
        }
    }
    return combineAndWrite(context, mirrored);
}

std::size_t SymmetricDabs::combineAndWrite(DabContext& context, bool& mirrored) {
    constexpr uint64_t kMirrorBit = 1ull << 31;
    m_order.clear();
    for (std::size_t i = 0; i < m_primary.vertices.size(); ++i) {
        m_order.push_back(static_cast<uint64_t>(m_primary.vertices[i]) << 32 | i);
    }
    if (m_mirror.present) {
        for (std::size_t i = 0; i < m_mirror.vertices.size(); ++i) {
            m_order.push_back(static_cast<uint64_t>(m_mirror.vertices[i]) << 32 | kMirrorBit | i);
        }
    }
    std::sort(m_order.begin(), m_order.end());

    const Mesh& level = context.mesh.level(context.level);
    m_vertices.clear();
    m_positions.clear();
    m_weights.clear();
    const auto proposal = [this](uint64_t entry) {
        const auto index = static_cast<std::size_t>(entry & (kMirrorBit - 1));
        return (entry & kMirrorBit) != 0 ? m_mirror.proposed[index] : m_primary.proposed[index];
    };
    const auto weightOf = [this](uint64_t entry) {
        const auto index = static_cast<std::size_t>(entry & (kMirrorBit - 1));
        return (entry & kMirrorBit) != 0 ? m_mirror.weights[index] : m_primary.weights[index];
    };
    // The straddle rule (symmetry.h): while the copies overlap, each brings 1 / (1 + overlap)
    // of its move and a vertex both reach takes the sum of the two, at most as far as one
    // full-strength dab moves it. On the mirror (overlap 1) that is the dab once; apart
    // (overlap 0) each copy moves its own vertices exactly as before.
    const float share = 1.0f / (1.0f + m_overlap);
    const float strongest = std::fabs(m_primary.world.strength);
    for (std::size_t i = 0; i < m_order.size();) {
        const auto vertex = static_cast<uint32_t>(m_order[i] >> 32);
        std::size_t end = i + 1;
        while (end < m_order.size() && (m_order[end] >> 32) == vertex) {
            ++end;
        }
        const Vec3 now = level.positions[vertex];
        Vec3 position = proposal(m_order[i]);
        float weight = weightOf(m_order[i]);
        bool fromMirror = (m_order[i] & kMirrorBit) != 0;
        if (end - i == 2) { // both copies reach it: the primary sorts first
            const float primaryWeight = weightOf(m_order[i]);
            const float copyWeight = weightOf(m_order[i + 1]);
            // Summed in an order-free way, so the mirror vertex gets the exact mirror image.
            const Vec3 moved = (proposal(m_order[i]) - now) + (proposal(m_order[i + 1]) - now);
            const float sum = primaryWeight + copyWeight;
            const float most =
                std::fmax(strongest, std::fmax(std::fabs(primaryWeight), std::fabs(copyWeight)));
            float scale = share;
            if (std::fabs(sum) * share > most) {
                scale = most / std::fabs(sum); // no further than one full dab: no overshoot
            }
            position = now + moved * scale;
            weight = sum * scale;
            fromMirror = copyWeight != 0.0f;
        } else if (m_overlap > 0.0f) {
            position = now + (position - now) * share;
            weight *= share;
        }
        mirrored = mirrored || (fromMirror && weight != 0.0f);
        m_vertices.push_back(vertex);
        m_positions.push_back(position);
        m_weights.push_back(weight);
        i = end;
    }
    if (m_vertices.empty()) {
        return 0;
    }
    // Vertices of weight 0 (fully frozen, or masked by the stamp or the stencil) are not
    // written or recorded at all (frozen_filter.h): they move 0.0.
    m_written.keepWeighted(m_vertices, m_positions, m_weights);
    if (m_written.vertices().empty()) {
        return 0;
    }
    context.recorder.recordBefore(m_written.vertices());
    return context.mesh.setPositions(context.level, m_written.vertices(), m_written.positions(),
                                     context.layer)
               ? m_written.vertices().size()
               : 0;
}

} // namespace cumadh::sculpt
