#include "paint/paint_stroke.h"

#include "core/bvh/level_bvh.h"
#include "core/math/worker_pool.h"
#include "core/mesh/mesh.h"
#include "core/scene/navigation.h"
#include "paint/face_gather.h"
#include "sculpt/stroke_engine.h"

#include <chrono>
#include <optional>
#include <utility>

namespace cre::paint {
namespace {

using Clock = std::chrono::steady_clock;

double milliseconds(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

} // namespace

PaintStroke::PaintStroke(ChannelStack& stack, uint32_t layer, const Mesh& level, const LevelBvh& bvh,
                         const UvCoverage& coverage, const PaintSettings& settings, const Camera& camera,
                         WorkerPool* pool)
    : m_stack(stack), m_layerId(layer), m_level(level), m_bvh(bvh), m_coverage(coverage),
      m_settings(settings), m_camera(camera), m_pool(pool), m_op(makePaintOp(settings, camera, stack.side())),
      m_falloff(settings.preset.falloff), m_sampler(settings.preset),
      m_alpha(settings.preset.stamp, settings.stampImage, settings.stencil, camera) {
    m_alpha.setPool(pool);
}

PaintStroke::~PaintStroke() = default;

bool PaintStroke::begin() {
    if (!m_stack.acceptsPaint(m_layerId) || m_level.uvs.size() != m_level.corners.size() ||
        m_level.uvs.empty() || m_coverage.side() != m_stack.side()) {
        return false;
    }
    m_layer = m_stack.layer(m_layerId);
    m_started = true;
    return true;
}

const TiledTexture& PaintStroke::texture() const { return m_layer->texels; }

const Tile* PaintStroke::tileAtStrokeStart(TileKey key) const {
    if (const auto it = m_touched.find(key); it != m_touched.end()) {
        return it->second.before.get();
    }
    return m_layer->texels.find(key);
}

void PaintStroke::add(const input::PointerSample& sample, Vec2 viewportPixels) {
    if (!m_started) {
        return;
    }
    m_viewport = viewportPixels;
    m_sampler.add(sample, m_dabs);
    for (const sculpt::Dab& dab : m_dabs) {
        applyScreenDab(dab);
    }
    m_dabs.clear();
}

void PaintStroke::applyScreenDab(const sculpt::Dab& dab) {
    ++m_stats.dabs;
    if (!m_seeded) {
        m_alpha.seed(dab); // the stroke's first dab seeds the stamp's randomness (§5)
        m_seeded = true;
    }
    const Ray ray = rayThroughPixel(m_camera, dab.position, m_viewport);
    const std::optional<RayHit> hit = m_bvh.raycast(m_level, ray);
    if (!hit) {
        return; // off the surface
    }
    const float radius = dab.radius * sculpt::worldUnitsPerPixelAt(m_camera, hit->point, m_viewport.y);
    if (!(radius > 0.0f)) {
        return;
    }
    // The screen direction (y down) in world units, for a stamp that follows the stroke.
    const Vec3 travel = m_camera.right() * dab.direction.x - m_camera.up() * dab.direction.y;
    paintDab(hit->point, radius, dab.strength, travel);
}

void PaintStroke::applyWorldDab(Vec3 centre, float radius, float strength, Vec2 viewportPixels) {
    if (!m_started) {
        return;
    }
    ++m_stats.dabs;
    if (!m_seeded) {
        m_alpha.seed(sculpt::Dab{});
        m_seeded = true;
    }
    m_viewport = viewportPixels;
    if (radius > 0.0f) {
        paintDab(centre, radius, strength, Vec3{});
    }
}

void PaintStroke::paintDab(Vec3 centre, float radius, float strength, Vec3 direction) {
    const auto started = Clock::now();
    m_faces.clear();
    gatherFaces(m_bvh, m_level, centre, radius, m_faces);
    m_triangles.build(m_level, m_faces, m_stack.side(), m_settings.padding, m_pool);
    const std::span<const TileKey> tiles = m_triangles.tiles();
    if (tiles.empty()) {
        return;
    }
    const auto found = Clock::now();

    // The dab's area-weighted plane (Dry Brush, the stamp's frame).
    Vec3 normalSum;
    Vec3 centroidSum;
    float areaSum = 0.0f;
    for (const UvTriangle& tri : m_triangles.triangles()) {
        const Vec3 c = cross(tri.p[1] - tri.p[0], tri.p[2] - tri.p[0]);
        const float area = length(c);
        normalSum += c;
        centroidSum += (tri.p[0] + tri.p[1] + tri.p[2]) * (area / 3.0f);
        areaSum += area;
    }
    PaintDab dab;
    dab.centre = centre;
    dab.radius = radius;
    dab.strength = strength;
    dab.averageNormal = normalize(normalSum);
    dab.averagePosition = areaSum > 0.0f ? centroidSum / areaSum : centre;
    dab.viewportPixels = m_viewport;
    if (m_alpha.active()) {
        const Vec3 n = dab.averageNormal;
        const Vec3 along = normalize(direction - n * dot(direction, n));
        m_alpha.place(sculpt::StampDabGeometry{centre, radius, n, along, m_camera.right(), m_camera.up()},
                      m_viewport);
    }

    // Tiles: keep each one's state at the stroke's start before its first write, and
    // allocate them all here, on this thread.
    const bool capped = !m_op->accumulates();
    m_work.assign(tiles.size(), Work{});
    for (std::size_t slot = 0; slot < tiles.size(); ++slot) {
        const TileKey key = tiles[slot];
        auto [it, inserted] = m_touched.try_emplace(key);
        Touched& touched = it->second;
        if (inserted) {
            if (const Tile* existing = m_layer->texels.find(key)) {
                touched.before = std::make_unique<Tile>(*existing);
            }
            if (capped) {
                touched.mask.assign(kTileTexels, 0.0f);
            }
        }
        m_work[slot].layerTile = &m_layer->texels.obtain(key);
        m_work[slot].before = touched.before.get();
        m_work[slot].mask = capped ? touched.mask.data() : nullptr;
    }
    m_op->prepareDab(dab, tiles, *this);
    const auto prepared = Clock::now();

    const auto chunk = [&](std::size_t begin, std::size_t end) {
        TexelScratch scratch;
        for (std::size_t slot = begin; slot < end; ++slot) {
            paintTile(m_work[slot], slot, dab, scratch);
        }
    };
    if (m_pool != nullptr) {
        m_pool->parallelFor(tiles.size(), 2, chunk);
    } else {
        chunk(0, tiles.size());
    }

    const auto paintedAt = Clock::now();
    uint64_t painted = 0;
    for (std::size_t slot = 0; slot < tiles.size(); ++slot) {
        painted += m_work[slot].painted;
        m_stack.markDirty(tiles[slot]);
        Touched& touched = m_touched[tiles[slot]];
        if (!touched.afterStale) {
            touched.afterStale = true;
            m_stale.push_back(tiles[slot]);
        }
    }
    if (painted > 0) {
        ++m_stats.hits;
        m_stats.texelsPainted += painted;
        m_stats.dabMilliseconds.push_back(static_cast<float>(milliseconds(Clock::now() - started)));
        m_stats.findMs += milliseconds(found - started);
        m_stats.prepareMs += milliseconds(prepared - found);
        m_stats.paintMs += milliseconds(paintedAt - prepared);
    }
}

void PaintStroke::paintTile(Work& work, std::size_t slot, const PaintDab& dab, TexelScratch& scratch) const {
    const bool accumulates = m_op->accumulates();
    const bool erases = m_op->erases();
    const bool weighs = m_op->weighs();
    const bool alpha = m_alpha.active();
    const int side = m_stack.side();
    const float inverseRadius = 1.0f / dab.radius;
    forEachTexel(m_triangles, slot, m_coverage, scratch,
                 [&](int texel, int x, int y, const UvTriangle& tri, const Barycentric& w) {
                     const Vec3 p = interpolate(tri, w);
                     const float d = length(p - dab.centre);
                     if (!(d <= dab.radius)) {
                         return;
                     }
                     float weight = m_falloff.sample(d * inverseRadius) * dab.strength;
                     if (alpha && weight > 0.0f) {
                         weight *= m_alpha.factorAt(p); // §5 stamp x stencil
                     }
                     const TexelPoint point{
                         p, tri.normal,
                         toUv({static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f}, tri.udim, side)};
                     if (weighs && weight > 0.0f) {
                         weight *= m_op->weightFactor(point);
                     }
                     if (!(weight > 0.0f)) {
                         return;
                     }
                     if (accumulates) {
                         const Rgba source = m_op->source(point);
                         work.layerTile->store(
                             texel, paintOver(work.layerTile->load(texel), source, source.a * weight));
                         ++work.painted;
                         return;
                     }
                     float& strongest = work.mask[texel];
                     if (weight <= strongest) {
                         return; // the stroke already put down at least this much here
                     }
                     strongest = weight;
                     const Rgba start = work.before != nullptr ? work.before->load(texel) : Rgba{};
                     if (erases) {
                         work.layerTile->store(texel, {start.r, start.g, start.b, start.a * (1.0f - weight)});
                     } else {
                         const Rgba source = m_op->source(point);
                         work.layerTile->store(texel, paintOver(start, source, source.a * weight));
                     }
                     ++work.painted;
                 });
}

void PaintStroke::recordAfters() {
    if (m_stale.empty()) {
        return;
    }
    // Each tile's copy is its own (the map does not change meanwhile), so the copies may
    // run in parallel.
    std::vector<Touched*> stale;
    stale.reserve(m_stale.size());
    for (const TileKey& key : m_stale) {
        Touched& touched = m_touched.find(key)->second;
        touched.afterStale = false;
        stale.push_back(&touched);
    }
    std::vector<const Tile*> current(m_stale.size());
    for (std::size_t i = 0; i < m_stale.size(); ++i) {
        current[i] = m_layer->texels.find(m_stale[i]); // allocated by the dab that wrote it
    }
    const auto copy = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            if (current[i] == nullptr) {
                stale[i]->after.reset();
            } else if (stale[i]->after) {
                *stale[i]->after = *current[i]; // same format and size: no allocation
            } else {
                stale[i]->after = std::make_unique<Tile>(*current[i]);
            }
        }
    };
    if (m_pool != nullptr) {
        m_pool->parallelFor(stale.size(), 8, copy);
    } else {
        copy(0, stale.size());
    }
    m_stale.clear();
}

std::unique_ptr<PaintStrokeDelta> PaintStroke::finish(std::string label) {
    if (!m_started) {
        return nullptr;
    }
    m_sampler.finish(m_dabs);
    for (const sculpt::Dab& dab : m_dabs) {
        applyScreenDab(dab);
    }
    m_dabs.clear();
    m_started = false;
    recordAfters(); // the last dabs' tiles; every other after is already copied

    std::vector<TileChange> changes;
    for (auto& [key, touched] : m_touched) {
        if (sameContent(touched.before.get(), touched.after.get())) {
            if (touched.before == nullptr) {
                m_layer->texels.put(key, nullptr); // allocated for the dab, never painted
                m_stack.markDirty(key);
            }
            continue;
        }
        changes.push_back({key, std::move(touched.before), std::move(touched.after)});
    }
    m_touched.clear();
    if (changes.empty()) {
        return nullptr;
    }
    return std::make_unique<PaintStrokeDelta>(m_stack, m_layerId, std::move(changes), std::move(label));
}

} // namespace cre::paint
