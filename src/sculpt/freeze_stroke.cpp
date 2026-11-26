#include "sculpt/freeze_stroke.h"

#include "core/mesh/freeze_mask.h"
#include "core/mesh/mesh.h"
#include "core/mesh/topological_mirror.h"
#include "core/multires/mirror_levels.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"

#include <algorithm>
#include <bit>
#include <optional>
#include <utility>

namespace cumadh::sculpt {

FreezeStroke::Mode FreezeStroke::modeFor(const StrokeSettings& settings) {
    if (settings.smooth) {
        return settings.invert ? Mode::Invert : Mode::Smooth;
    }
    return settings.invert ? Mode::Erase : Mode::Paint;
}

float FreezeStroke::update(Mode mode, float f, float w, float mean) {
    float value = f;
    switch (mode) {
    case Mode::Paint: value = f + (1.0f - f) * w; break;
    case Mode::Erase: value = f - f * w; break;
    case Mode::Smooth: value = f + (mean - f) * w; break;
    case Mode::Invert: value = f + (1.0f - 2.0f * f) * w; break;
    }
    return snapFreeze(std::clamp(value, 0.0f, 1.0f));
}

FreezeStroke::FreezeStroke(MultiresMesh& mesh, const StrokeSettings& settings, const Camera& camera)
    : m_mesh(mesh), m_settings(settings), m_camera(camera), m_mode(modeFor(settings)),
      m_falloff(settings.preset.falloff), m_sampler(settings.preset), m_recorder(mesh),
      m_alpha(settings.preset.stamp, settings.stampImage, settings.stencil, camera) {}

FreezeStroke::~FreezeStroke() = default;

bool FreezeStroke::begin() {
    m_level = m_mesh.activeLevel();
    if (m_mesh.levelBvh(m_level) == nullptr || !m_recorder.beginStroke(m_level)) {
        return false;
    }
    m_started = true;
    const SymmetryMode mode = m_settings.symmetry.mode;
    if (mode == SymmetryMode::Tangent || mode == SymmetryMode::Topological) {
        if (!m_settings.symmetry.topology) {
            m_stats.symmetryProblem = "no topological mirror has been found for this object";
        } else {
            m_map = m_settings.symmetry.topology->forLevel(m_mesh, m_level, &m_stats.symmetryProblem);
        }
    }
    return true;
}

void FreezeStroke::add(const input::PointerSample& sample, Vec2 viewportPixels) {
    if (!m_started) {
        return;
    }
    m_viewport = viewportPixels;
    m_sampler.add(sample, m_dabs);
    applyDabs();
}

std::unique_ptr<FreezeDelta> FreezeStroke::finish(std::string label) {
    if (!m_started) {
        return nullptr;
    }
    m_sampler.finish(m_dabs);
    applyDabs();
    m_started = false;
    return m_recorder.endStroke(std::move(label));
}

void FreezeStroke::applyDabs() {
    for (const Dab& dab : m_dabs) {
        m_alpha.seed(dab); // the stroke's first dab seeds the stamp's randomness
        applyDab(dab);
    }
    m_dabs.clear();
}

void FreezeStroke::gatherWeights(Vec3 centre, float radius, float strength) {
    m_gathered.clear();
    m_mesh.gather(centre, radius, m_gathered);
    const Mesh& level = m_mesh.level(m_level);
    for (const GatherHit& g : m_gathered) {
        const float alpha = m_alpha.active() ? m_alpha.factor(level, g.vertex) : 1.0f;
        const float w = std::clamp(m_falloff.sample(g.distance / radius) * strength * alpha, 0.0f, 1.0f);
        // A non-negative float's bits sort like its value: the largest weight of a vertex
        // reached twice sorts last.
        m_entries.push_back(uint64_t{g.vertex} << 32 | std::bit_cast<uint32_t>(w));
    }
}

void FreezeStroke::applyDab(const Dab& dab) {
    ++m_stats.dabs;
    const Ray ray = rayThroughPixel(m_camera, dab.position, m_viewport);
    const std::optional<RayHit> hit = m_mesh.raycast(ray);
    if (!hit) {
        return; // off the surface: this dab does nothing
    }
    const float radius = dab.radius * worldUnitsPerPixelAt(m_camera, hit->point, m_viewport.y);
    if (!(radius > 0.0f)) {
        return;
    }
    if (m_alpha.active()) {
        // No region scan here: the stamp faces the camera (a zero normal, stamp.h).
        const Vec3 travel = m_camera.right() * dab.direction.x - m_camera.up() * dab.direction.y;
        m_alpha.place(
            StampDabGeometry{hit->point, radius, Vec3{}, normalize(travel), m_camera.right(), m_camera.up()},
            m_viewport);
    }
    m_entries.clear();
    gatherWeights(hit->point, radius, dab.strength);
    const SymmetryMode symmetry = m_settings.symmetry.mode;
    if (symmetry == SymmetryMode::World || symmetry == SymmetryMode::Local) {
        const MirrorPlane& plane = m_settings.symmetry.plane;
        if (m_alpha.active()) { // the mirror image of the primary's stamp
            const StampDabFrame& primary = m_alpha.stampFrame();
            m_alpha.placeMirror(plane.reflect(hit->point), plane.reflectVector(primary.axisU),
                                plane.reflectVector(primary.axisV));
        }
        gatherWeights(plane.reflect(hit->point), radius, dab.strength);
    } else if (m_map != nullptr) {
        const std::size_t primary = m_entries.size();
        for (std::size_t i = 0; i < primary; ++i) {
            const uint32_t partner = m_map->mirrorOf(static_cast<uint32_t>(m_entries[i] >> 32));
            if (partner != MirrorMap::kNone) {
                m_entries.push_back(uint64_t{partner} << 32 | (m_entries[i] & 0xffffffffu));
            }
        }
    }
    std::sort(m_entries.begin(), m_entries.end());
    m_vertices.clear();
    m_weights.clear();
    for (std::size_t i = 0; i < m_entries.size(); ++i) {
        const auto vertex = static_cast<uint32_t>(m_entries[i] >> 32);
        if (i + 1 < m_entries.size() && (m_entries[i + 1] >> 32) == vertex) {
            continue; // the same vertex with a larger weight follows
        }
        m_vertices.push_back(vertex);
        m_weights.push_back(std::bit_cast<float>(static_cast<uint32_t>(m_entries[i] & 0xffffffffu)));
    }
    if (m_vertices.empty()) {
        return;
    }

    const Mesh& level = m_mesh.level(m_level);
    if (m_mode == Mode::Smooth) {
        neighbourMeans(level, *m_mesh.levelBvh(m_level));
    }
    m_values.resize(m_vertices.size());
    for (std::size_t i = 0; i < m_vertices.size(); ++i) {
        const float mean = m_mode == Mode::Smooth ? m_means[i] : 0.0f;
        m_values[i] = update(m_mode, freezeAt(level, m_vertices[i]), m_weights[i], mean);
    }
    m_recorder.recordBefore(m_vertices);
    if (m_mesh.setFreeze(m_level, m_vertices, m_values)) {
        ++m_stats.hits;
        m_stats.verticesMoved += m_vertices.size(); // here: vertices whose mask was written
    }
}

// As DabRegion::scan's neighbour means (dab_region.h), of the mask instead of positions:
// every face using a dab vertex lies in that vertex's BVH leaf or a neighbour of it, so
// the leaves are visited in ascending order and each face once, in a fixed order.
void FreezeStroke::neighbourMeans(const Mesh& level, const LevelBvh& bvh) {
    const std::size_t words = (level.positions.size() + 63) / 64;
    if (m_inDab.size() != words) {
        m_inDab.assign(words, 0);
    }
    if (m_leafSeen.size() != bvh.leaves().size()) {
        m_leafSeen.assign(bvh.leaves().size(), 0);
    }
    m_leaves.clear();
    const auto addLeaf = [this](uint32_t leaf) {
        if (m_leafSeen[leaf] == 0) {
            m_leafSeen[leaf] = 1;
            m_leaves.push_back(leaf);
        }
    };
    for (const uint32_t v : m_vertices) {
        m_inDab[v / 64] |= uint64_t{1} << (v % 64);
        const uint32_t leaf = bvh.leafOfVertex(v);
        if (leaf != LevelBvh::kNoIndex && m_leafSeen[leaf] != 2) {
            addLeaf(leaf);
            m_leafSeen[leaf] = 2;
            for (const uint32_t neighbour : bvh.neighbours(leaf)) {
                addLeaf(neighbour);
            }
        }
    }
    std::sort(m_leaves.begin(), m_leaves.end());
    m_sum.assign(m_vertices.size(), 0.0f);
    m_count.assign(m_vertices.size(), 0);
    const auto inDab = [this](uint32_t v) { return (m_inDab[v / 64] >> (v % 64) & 1u) != 0; };
    // m_vertices is ascending (sorted entries), so a vertex's index is a binary search.
    const auto indexOf = [this](uint32_t v) {
        return static_cast<std::size_t>(std::lower_bound(m_vertices.begin(), m_vertices.end(), v) -
                                        m_vertices.begin());
    };
    for (const uint32_t leaf : m_leaves) {
        const LevelBvh::Leaf& range = bvh.leaves()[leaf];
        for (uint32_t cell = range.cellBegin; cell < range.cellEnd; ++cell) {
            const FaceRun run = bvh.faceRun(cell);
            for (uint32_t face = run.first; face < run.first + run.count; ++face) {
                const std::span<const uint32_t> corners = level.faceVertices(face);
                const std::size_t n = corners.size();
                for (std::size_t c = 0; c < n; ++c) {
                    const uint32_t a = corners[c];
                    const uint32_t b = corners[(c + 1) % n];
                    if (a == b) {
                        continue;
                    }
                    if (inDab(a)) {
                        const std::size_t i = indexOf(a);
                        m_sum[i] += freezeAt(level, b);
                        ++m_count[i];
                    }
                    if (inDab(b)) {
                        const std::size_t i = indexOf(b);
                        m_sum[i] += freezeAt(level, a);
                        ++m_count[i];
                    }
                }
            }
        }
    }
    m_means.resize(m_vertices.size());
    for (std::size_t i = 0; i < m_vertices.size(); ++i) {
        m_means[i] =
            m_count[i] > 0 ? m_sum[i] / static_cast<float>(m_count[i]) : freezeAt(level, m_vertices[i]);
    }
    for (const uint32_t v : m_vertices) {
        m_inDab[v / 64] = 0;
    }
    for (const uint32_t leaf : m_leaves) {
        m_leafSeen[leaf] = 0;
    }
}

} // namespace cumadh::sculpt
