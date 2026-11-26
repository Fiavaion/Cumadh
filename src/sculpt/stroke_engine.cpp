#include "sculpt/stroke_engine.h"

#include "core/mesh/mesh.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"
#include "sculpt/symmetric_dabs.h"

#include <chrono>
#include <cmath>
#include <optional>
#include <utility>

namespace cumadh::sculpt {
namespace {

using Clock = std::chrono::steady_clock;

double milliseconds(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

} // namespace

float worldUnitsPerPixelAt(const Camera& camera, Vec3 point, float viewportHeightPixels) {
    if (camera.projection == ProjectionMode::Orthographic) {
        return camera.worldUnitsPerPixel(viewportHeightPixels); // the same at every depth
    }
    const float depth = dot(point - camera.eye(), camera.forward());
    const float height = 2.0f * depth * std::tan(camera.fieldOfViewY * 0.5f);
    return height / std::fmax(viewportHeightPixels, 1.0f);
}

StrokeEngine::StrokeEngine(MultiresMesh& mesh, const StrokeSettings& settings, const Camera& camera,
                           WorkerPool* pool)
    : m_mesh(mesh), m_settings(settings), m_camera(camera), m_op(makeBrushOp(settings.brush)),
      m_falloff(settings.preset.falloff), m_sampler(settings.preset), m_recorder(mesh),
      m_alpha(settings.preset.stamp, settings.stampImage, settings.stencil, camera) {
    m_alpha.setPool(pool);
}

StrokeEngine::~StrokeEngine() = default;

bool StrokeEngine::begin() {
    m_level = m_mesh.activeLevel();
    if (m_settings.brush == BrushKind::Freeze) {
        return false; // the Freeze brush paints the mask: sculpt::FreezeStroke
    }
    if (m_mesh.levelBvh(m_level) == nullptr || !m_recorder.beginStroke(m_level, m_settings.layer)) {
        return false;
    }
    m_started = true;
    if (m_settings.symmetry.active()) {
        m_symmetric = std::make_unique<SymmetricDabs>(m_settings.symmetry);
        if (!m_symmetric->begin(m_mesh, m_level, m_stats.symmetryProblem)) {
            m_symmetric.reset(); // the stroke runs without symmetry
        }
    }
    return true;
}

void StrokeEngine::add(const input::PointerSample& sample, Vec2 viewportPixels) {
    if (!m_started) {
        return;
    }
    m_viewport = viewportPixels;
    m_sampler.add(sample, m_dabs);
    applyDabs();
}

std::unique_ptr<StrokeDelta> StrokeEngine::finish(std::string label) {
    if (!m_started) {
        return nullptr;
    }
    m_sampler.finish(m_dabs);
    applyDabs();
    m_started = false;
    return m_recorder.endStroke(std::move(label));
}

void StrokeEngine::applyDabs() {
    for (const Dab& dab : m_dabs) {
        m_alpha.seed(dab); // the stroke's first dab seeds the stamp's randomness
        if (m_op->scatterCount() > 0) {
            scatter(dab);
        } else {
            applyDab(dab);
        }
    }
    m_dabs.clear();
}

float StrokeEngine::nextRandom() {
    // splitmix64: the same sequence on every platform (std:: distributions are not).
    uint64_t z = (m_random += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    return static_cast<float>(z >> 40) * (1.0f / 16777216.0f); // 24 bits: exact in a float
}

void StrokeEngine::scatter(const Dab& dab) {
    if (!m_seeded) {
        // Seeded by where and when the stroke starts: a repeated stroke sprays the same.
        m_random = strokeSeed(dab);
        m_seeded = true;
    }
    for (int i = 0; i < m_op->scatterCount(); ++i) {
        // A uniform point of the unit disc by rejection (no trigonometry, so no
        // platform-dependent rounding).
        Vec2 offset;
        do {
            offset = Vec2{nextRandom() * 2.0f - 1.0f, nextRandom() * 2.0f - 1.0f};
        } while (dot(offset, offset) > 1.0f);
        Dab spray = dab;
        spray.position = dab.position + offset * dab.radius;
        spray.radius = dab.radius * (0.25f + 0.25f * nextRandom());
        spray.strength = dab.strength * (0.5f + 0.5f * nextRandom());
        applyDab(spray);
    }
}

void StrokeEngine::latch(Vec3 hit, float radius, float strength) {
    m_gathered.clear();
    m_mesh.gather(hit, radius, m_gathered);
    m_vertices.clear();
    m_weights.clear();
    m_latchedPositions.clear();
    const Mesh& level = m_mesh.level(m_level);
    for (const GatherHit& g : m_gathered) {
        m_vertices.push_back(g.vertex);
        // ARCHITECTURE §2.3: weight x (1 - freeze), taken once with the latch.
        m_weights.push_back(m_falloff.sample(g.distance / radius) * strength * unfrozen(level, g.vertex));
        m_latchedPositions.push_back(level.positions[g.vertex]);
    }
    m_anchor = hit;
    m_latched = true;
    m_region.scan(level, *m_mesh.levelBvh(m_level), m_vertices, false);
    m_latchedNormal = m_region.averageNormal();
    if (m_alpha.active()) { // the latched set keeps the stamp and stencil of the latch
        m_alpha.place(stampGeometry(hit, radius, m_latchedNormal, Vec3{}), m_viewport);
        m_alpha.modulate(level, m_vertices, m_weights);
    }
}

StampDabGeometry StrokeEngine::stampGeometry(Vec3 centre, float radius, Vec3 normal, Vec3 direction) const {
    return StampDabGeometry{centre, radius, normal, direction, m_camera.right(), m_camera.up()};
}

void StrokeEngine::applyDab(const Dab& dab) {
    ++m_stats.dabs;
    if (m_op->pressesOnce() && m_stats.hits > 0) {
        return; // Imprint: the stroke has pressed its one dab
    }
    if (m_symmetric) {
        DabContext context{m_mesh,
                           m_level,
                           *m_op,
                           m_falloff,
                           m_region,
                           m_recorder,
                           m_camera,
                           m_viewport,
                           m_settings.invert,
                           m_settings.layer,
                           m_alpha.active() ? &m_alpha : nullptr};
        bool mirrored = false;
        if (const std::size_t moved = m_symmetric->apply(context, dab, mirrored); moved > 0) {
            ++m_stats.hits;
            m_stats.verticesMoved += moved;
            m_stats.mirroredDabs += mirrored ? 1u : 0u;
        }
        return;
    }
    const auto started = Clock::now();
    const Ray ray = rayThroughPixel(m_camera, dab.position, m_viewport);
    WorldDab world;
    world.strength = dab.strength;
    world.invert = m_settings.invert;
    world.viewDirection = m_camera.forward();

    if (m_op->latchesVertices() && m_latched) {
        // Where the cursor is now, in the view plane through the latched point.
        const float along = dot(ray.direction, world.viewDirection);
        if (std::fabs(along) < 1e-6f) {
            return;
        }
        const float t = dot(m_anchor - ray.origin, world.viewDirection) / along;
        world.centre = m_anchor;
        world.averageNormal = m_latchedNormal;
        world.grabOffset = ray.origin + ray.direction * t - m_anchor;
    } else {
        const std::optional<RayHit> hit = m_mesh.raycast(ray);
        if (!hit) {
            return; // off the surface: this dab does nothing
        }
        world.centre = hit->point;
        world.radius = dab.radius * worldUnitsPerPixelAt(m_camera, hit->point, m_viewport.y);
        if (!(world.radius > 0.0f)) {
            return;
        }
        if (m_op->latchesVertices()) {
            latch(hit->point, world.radius, dab.strength); // the first dab: offset zero
        } else {
            m_gathered.clear();
            m_mesh.gather(hit->point, world.radius, m_gathered);
            m_vertices.clear();
            m_weights.clear();
            const Mesh& gatheredLevel = m_mesh.level(m_level);
            for (const GatherHit& g : m_gathered) {
                m_vertices.push_back(g.vertex);
                // ARCHITECTURE §2.3: weight x (1 - freeze).
                m_weights.push_back(m_falloff.sample(g.distance / world.radius) * dab.strength *
                                    unfrozen(gatheredLevel, g.vertex));
            }
        }
    }
    if (m_vertices.empty()) {
        return;
    }

    const Mesh& level = m_mesh.level(m_level);
    if (!m_op->latchesVertices()) {
        m_region.scan(level, *m_mesh.levelBvh(m_level), m_vertices, m_op->needsNeighbours(),
                      m_op->needsVertexNormals());
        world.averageNormal = m_region.averageNormal();
        world.averagePosition = m_region.averagePosition();
        if (!m_planeLocked) {
            m_lockedOrigin = world.averagePosition;
            m_lockedNormal = world.averageNormal;
            m_planeLocked = m_op->locksPlane();
        }
        world.planeOrigin = m_op->locksPlane() ? m_lockedOrigin : world.averagePosition;
        world.planeNormal = m_op->locksPlane() ? m_lockedNormal : world.averageNormal;
        // The screen direction (y down) in world units, in the plane of the dab.
        const Vec3 travel = m_camera.right() * dab.direction.x - m_camera.up() * dab.direction.y;
        world.strokeDirection = normalize(travel - world.averageNormal * dot(travel, world.averageNormal));
        if (m_alpha.active()) { // x stamp x stencil (dab_alpha.h)
            m_alpha.place(
                stampGeometry(world.centre, world.radius, world.averageNormal, world.strokeDirection),
                m_viewport);
            m_alpha.modulate(level, m_vertices, m_weights);
        }
    }
    const auto found = Clock::now();
    m_positions.resize(m_vertices.size());
    const BrushInput input{level,
                           m_vertices,
                           m_weights,
                           m_latchedPositions,
                           m_region.neighbourMean(),
                           world,
                           m_region.vertexNormal()};
    m_op->apply(input, m_positions);
    const auto brushed = Clock::now();

    // Vertices of weight 0 (fully frozen, or masked by the stamp or the stencil) are not
    // written or recorded at all (frozen_filter.h): they move 0.0.
    m_written.keepWeighted(m_vertices, m_positions, m_weights);
    if (m_written.vertices().empty()) {
        return;
    }
    m_recorder.recordBefore(m_written.vertices());
    if (m_mesh.setPositions(m_level, m_written.vertices(), m_written.positions(), m_settings.layer)) {
        ++m_stats.hits;
        m_stats.verticesMoved += m_written.vertices().size();
        m_stats.findMs += milliseconds(found - started);
        m_stats.brushMs += milliseconds(brushed - found);
        m_stats.writeMs += milliseconds(Clock::now() - brushed);
    }
}

} // namespace cumadh::sculpt
