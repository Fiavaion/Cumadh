#include "paint/gpu_paint_stroke.h"

#include "core/bvh/level_bvh.h"
#include "core/math/worker_pool.h"
#include "core/mesh/mesh.h"
#include "core/scene/navigation.h"
#include "paint/face_gather.h"
#include "paint/ops/clone_op.h"
#include "sculpt/stroke_engine.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>
#include <utility>

namespace cumadh::paint {
namespace {

using Clock = std::chrono::steady_clock;

double milliseconds(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

GpuOp gpuOpOf(PaintBrushKind kind) {
    switch (kind) {
    case PaintBrushKind::Paint: return GpuOp::Paint;
    case PaintBrushKind::Airbrush: return GpuOp::Airbrush;
    case PaintBrushKind::DryBrush: return GpuOp::DryBrush;
    case PaintBrushKind::Clone: return GpuOp::Clone;
    case PaintBrushKind::Projection: return GpuOp::Projection;
    case PaintBrushKind::Eraser: return GpuOp::Erase;
    }
    return GpuOp::Paint;
}

std::shared_ptr<const GpuImage> alphaImage(const sculpt::AlphaImage& image) {
    auto out = std::make_shared<GpuImage>();
    out->width = image.width();
    out->height = image.height();
    out->channels = 1;
    out->texels.reserve(static_cast<std::size_t>(image.width()) * static_cast<std::size_t>(image.height()));
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            out->texels.push_back(image.texel(x, y));
        }
    }
    return out;
}

std::shared_ptr<const GpuImage> colourImage(const ProjectionImage& image) {
    auto out = std::make_shared<GpuImage>();
    out->width = image.width();
    out->height = image.height();
    out->channels = 4;
    out->texels.reserve(static_cast<std::size_t>(image.width()) * static_cast<std::size_t>(image.height()) *
                        4);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const Rgba& t = image.texel(x, y);
            out->texels.insert(out->texels.end(), {t.r, t.g, t.b, t.a});
        }
    }
    return out;
}

} // namespace

GpuPaintStroke::GpuPaintStroke(ChannelStack& stack, uint32_t layer, const Mesh& level, const LevelBvh& bvh,
                               const UvCoverage& coverage, const PaintSettings& settings,
                               const Camera& camera, GpuTileCache& cache, WorkerPool* pool)
    : m_stack(stack), m_layerId(layer), m_level(level), m_bvh(bvh), m_coverage(coverage),
      m_settings(settings), m_camera(camera), m_cache(cache), m_pool(pool),
      m_op(makePaintOp(settings, camera, stack.side())), m_gpuOp(gpuOpOf(settings.brush)),
      m_falloff(settings.preset.falloff), m_sampler(settings.preset),
      m_alpha(settings.preset.stamp, settings.stampImage, settings.stencil, camera) {}

bool GpuPaintStroke::begin() {
    if (!m_stack.acceptsPaint(m_layerId) || m_level.uvs.size() != m_level.corners.size() ||
        m_level.uvs.empty() || m_coverage.side() != m_stack.side() ||
        !(m_cache.format() == m_stack.format())) {
        return false;
    }
    m_layer = m_stack.layer(m_layerId);
    if (m_alpha.stampOn()) {
        m_stampImage = alphaImage(*m_settings.stampImage);
    }
    if (m_alpha.stencilOn()) {
        m_stencilImage = alphaImage(*m_settings.stencil.image);
        m_stencilFrame = sculpt::makeStencilFrame(m_settings.stencil.options, m_settings.stencil.placement,
                                                  *m_settings.stencil.image);
    }
    if (m_gpuOp == GpuOp::Projection && m_settings.projection) {
        m_projectionImage = colourImage(*m_settings.projection);
        m_projectionFrame =
            sculpt::makeStencilFrame(sculpt::StencilOptions{}, m_settings.projectionPlacement,
                                     m_settings.projection->width(), m_settings.projection->height());
    }
    m_started = true;
    return true;
}

void GpuPaintStroke::add(const input::PointerSample& sample, Vec2 viewportPixels) {
    if (!m_started) {
        return;
    }
    m_viewport = viewportPixels;
    m_sampler.add(sample, m_dabs);
    m_pending.insert(m_pending.end(), m_dabs.begin(), m_dabs.end());
    m_dabs.clear();
}

void GpuPaintStroke::addWorldDab(Vec3 centre, float radius, float strength, Vec2 viewportPixels) {
    if (m_started) {
        m_worldDabs.push_back({centre, radius, strength, viewportPixels});
    }
}

GpuPassSetup GpuPaintStroke::setup(bool batch) const {
    GpuPassSetup s;
    s.op = m_gpuOp;
    s.batch = batch;
    s.stamp = !batch && m_alpha.stampOn();
    s.stencil = m_alpha.stencilOn();
    s.side = m_stack.side();
    s.padding = m_settings.padding;
    s.colour = {m_settings.colour.r, m_settings.colour.g, m_settings.colour.b, 1.0f};
    s.cloneOffset = m_settings.cloneOffset;
    s.falloff = &m_falloff;
    s.stencilFrame = m_stencilFrame;
    if (m_stencilImage) {
        s.stencilWidth = m_stencilImage->width;
        s.stencilHeight = m_stencilImage->height;
    }
    const PixelProjection view(m_camera, Vec2{1.0f, 1.0f});
    s.eye = view.eye();
    s.forward = view.forward();
    s.right = view.right();
    s.up = view.up();
    s.orthographic = view.orthographic();
    s.halfHeight = view.halfHeight();
    s.projectionFrame = m_projectionFrame;
    if (m_projectionImage) {
        s.projectionWidth = m_projectionImage->width;
        s.projectionHeight = m_projectionImage->height;
    }
    if (m_stampImage) {
        s.stampWidth = m_stampImage->width;
        s.stampHeight = m_stampImage->height;
    }
    return s;
}

GpuPassDab GpuPaintStroke::passDab(const PaintDab& dab) const {
    GpuPassDab out;
    out.centre = dab.centre;
    out.radius = dab.radius;
    out.inverseRadius = 1.0f / dab.radius; // as PaintStroke::paintTile and paintBatch
    out.strength = dab.strength;
    // DryBrushOp::prepareDab.
    out.dryOrigin = dab.averagePosition;
    out.dryNormal = dab.averageNormal;
    const float depth = m_settings.dryDepth * dab.radius;
    out.dryScale = depth > 0.0f ? 1.0f / depth : 0.0f;
    if (m_alpha.stampOn()) {
        const sculpt::StampDabFrame& frame = m_alpha.stampFrame();
        out.stampCentre = frame.centre;
        out.stampAxisU = frame.axisU;
        out.stampAxisV = frame.axisV;
        out.stampStrength = frame.strength;
        out.stampFade = frame.fade;
        out.stampInvert = frame.invert;
    }
    // The PixelProjection the stencil (DabAlpha::place) and Projection (ProjectionOp::
    // prepareDab) build for the dab's viewport.
    const PixelProjection projection(m_camera, dab.viewportPixels);
    out.halfWidth = projection.halfWidth();
    out.size = projection.size();
    return out;
}

bool GpuPaintStroke::touchTiles(GpuWork& work, std::vector<GpuPassTile>& tileSlots) {
    const bool capped = !m_op->accumulates();
    const std::span<const TileKey> keys = m_triangles.tiles();
    tileSlots.assign(keys.size(), GpuPassTile{});
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const TileKey key = keys[i];
        auto [it, inserted] = m_touched.try_emplace(key);
        Touched& touched = it->second;
        if (inserted) {
            const Tile* existing = m_layer->texels.find(key);
            touched.live = m_cache.layerSlot(m_layerId, key, existing, work);
            if (touched.live == kGpuNone) {
                return false;
            }
            m_cache.pin(m_layerId, key, true);
            if (capped && existing != nullptr) {
                touched.start = m_cache.scratchSlot(work);
                if (touched.start == kGpuNone) {
                    return false;
                }
                work.copies.emplace_back(touched.live, touched.start);
            }
            if (capped) {
                touched.mask = m_cache.maskSlot(work);
                if (touched.mask == kGpuNone) {
                    return false;
                }
            }
        }
        tileSlots[i] = {touched.live, touched.start, touched.mask};
        touched.lastBuild = m_build;
        touched.stale = true;
        m_dirty.insert(key);
    }
    return true;
}

bool GpuPaintStroke::paintBatch(const std::vector<PaintDab>& batch, GpuWork& work) {
    const auto started = Clock::now();
    // The faces any dab reaches, each once, in the order the dabs first reach them
    // (PaintStroke::paintBatch).
    if (m_faceBatch.size() != m_level.faceCount()) {
        m_faceBatch.assign(m_level.faceCount(), 0);
    }
    ++m_batchNumber;
    m_faces.clear();
    // Each dab's faces on the pool (each into its own list), then merged in dab order: the
    // order one dab after another gives.
    m_dabFaces.resize(std::max(m_dabFaces.size(), batch.size()));
    const auto gather = [&](std::size_t begin, std::size_t end) {
        for (std::size_t d = begin; d < end; ++d) {
            m_dabFaces[d].clear();
            gatherFaces(m_bvh, m_level, batch[d].centre, batch[d].radius, m_dabFaces[d]);
        }
    };
    if (m_pool != nullptr) {
        m_pool->parallelFor(batch.size(), 2, gather);
    } else {
        gather(0, batch.size());
    }
    for (std::size_t d = 0; d < batch.size(); ++d) {
        for (const uint32_t face : m_dabFaces[d]) {
            if (m_faceBatch[face] != m_batchNumber) {
                m_faceBatch[face] = m_batchNumber;
                m_faces.push_back(face);
            }
        }
    }
    const auto gathered = Clock::now();
    m_triangles.build(m_level, m_faces, m_stack.side(), m_settings.padding, m_pool);
    if (m_triangles.tiles().empty()) {
        return true;
    }
    if (m_alpha.stencilOn()) {
        m_alpha.place(sculpt::StampDabGeometry{batch.front().centre, batch.front().radius, Vec3{0, 0, 1},
                                               Vec3{1, 0, 0}, m_camera.right(), m_camera.up()},
                      m_viewport);
    }
    std::vector<GpuPassTile> slots;
    if (!touchTiles(work, slots)) {
        return false;
    }
    const auto prepared = Clock::now();
    std::vector<GpuPassDab> dabs;
    dabs.reserve(batch.size());
    for (const PaintDab& dab : batch) {
        dabs.push_back(passDab(dab));
    }
    work.passes.emplace_back();
    packPaintPass(setup(true), dabs, m_triangles, slots, m_coverage, {}, work.passes.back(), m_pool);
    m_stats.hits += static_cast<uint32_t>(batch.size());
    const auto packed = Clock::now();
    const double ms = milliseconds(packed - started);
    // As PaintStroke's phases: finding faces, preparing (triangles and tile slots), and here
    // packing the pass instead of painting texels.
    m_stats.findMs += milliseconds(gathered - started);
    m_stats.prepareMs += milliseconds(prepared - gathered);
    m_stats.paintMs += milliseconds(packed - prepared);
    for (std::size_t i = 0; i < batch.size(); ++i) {
        m_stats.dabMilliseconds.push_back(static_cast<float>(ms / static_cast<double>(batch.size())));
    }
    return true;
}

bool GpuPaintStroke::paintDab(const sculpt::Dab& dab, GpuWork& work) {
    // PaintStroke::applyScreenDab.
    ++m_stats.dabs;
    if (!m_seeded) {
        m_alpha.seed(dab);
        m_seeded = true;
    }
    const Ray ray = rayThroughPixel(m_camera, dab.position, m_viewport);
    const std::optional<RayHit> hit = m_bvh.raycast(m_level, ray);
    if (!hit) {
        return true;
    }
    const float radius = dab.radius * sculpt::worldUnitsPerPixelAt(m_camera, hit->point, m_viewport.y);
    if (!(radius > 0.0f)) {
        return true;
    }
    const Vec3 travel = m_camera.right() * dab.direction.x - m_camera.up() * dab.direction.y;
    return paintWorldDab(hit->point, radius, dab.strength, travel, work);
}

bool GpuPaintStroke::paintWorldDab(Vec3 centre, float radius, float strength, Vec3 direction, GpuWork& work) {
    // PaintStroke::paintDab, up to the texels.
    const auto started = Clock::now();
    m_faces.clear();
    gatherFaces(m_bvh, m_level, centre, radius, m_faces);
    m_triangles.build(m_level, m_faces, m_stack.side(), m_settings.padding, m_pool);
    if (m_triangles.tiles().empty()) {
        return true;
    }
    PaintDab dab;
    dab.centre = centre;
    dab.radius = radius;
    dab.strength = strength;
    dabPlane(m_triangles, centre, dab.averageNormal, dab.averagePosition);
    dab.viewportPixels = m_viewport;
    if (m_alpha.active()) {
        const Vec3 n = dab.averageNormal;
        const Vec3 along = normalize(direction - n * dot(direction, n));
        m_alpha.place(sculpt::StampDabGeometry{centre, radius, n, along, m_camera.right(), m_camera.up()},
                      m_viewport);
    }
    std::vector<GpuPassTile> slots;
    if (!touchTiles(work, slots)) {
        return false;
    }
    // CloneOp::prepareDab's sources: the stroke-start tile where the stroke touched it,
    // else the layer's own (untouched, so still as at the stroke's start).
    std::vector<GpuCloneSource> clone;
    if (m_gpuOp == GpuOp::Clone) {
        std::vector<TileKey> keys;
        cloneSourceKeys(m_triangles.tiles(), m_settings.cloneOffset, m_stack.side(), keys);
        std::sort(keys.begin(), keys.end());
        keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
        for (const TileKey& key : keys) {
            uint32_t slot = kGpuNone;
            if (const auto it = m_touched.find(key); it != m_touched.end()) {
                slot = it->second.start;
            } else if (const Tile* tile = m_layer->texels.find(key)) {
                slot = m_cache.layerSlot(m_layerId, key, tile, work);
                if (slot == kGpuNone) {
                    return false;
                }
            }
            clone.push_back({key, slot});
        }
    }
    const GpuPassDab passed = passDab(dab);
    work.passes.emplace_back();
    packPaintPass(setup(false), std::span<const GpuPassDab>(&passed, 1), m_triangles, slots, m_coverage,
                  clone, work.passes.back(), m_pool);
    ++m_stats.hits;
    const double ms = milliseconds(Clock::now() - started);
    m_stats.findMs += ms;
    m_stats.dabMilliseconds.push_back(static_cast<float>(ms));
    return true;
}

bool GpuPaintStroke::resolve(GpuWork& work) {
    for (const WorldDab& world : m_worldDabs) {
        // PaintStroke::applyWorldDab.
        ++m_stats.dabs;
        if (!m_seeded) {
            m_alpha.seed(sculpt::Dab{});
            m_seeded = true;
        }
        m_viewport = world.viewport;
        if (world.radius > 0.0f && !paintWorldDab(world.centre, world.radius, world.strength, Vec3{}, work)) {
            return false;
        }
    }
    m_worldDabs.clear();
    if (m_pending.empty()) {
        return true;
    }
    // PaintStroke::resolve.
    if (!m_op->resolvesPerBatch() || m_op->accumulates() || m_alpha.stampOn()) {
        for (const sculpt::Dab& dab : m_pending) {
            if (!paintDab(dab, work)) {
                return false;
            }
        }
        m_pending.clear();
        return true;
    }
    std::vector<PaintDab> batch;
    for (const sculpt::Dab& dab : m_pending) {
        ++m_stats.dabs;
        if (!m_seeded) {
            m_alpha.seed(dab);
            m_seeded = true;
        }
        const Ray ray = rayThroughPixel(m_camera, dab.position, m_viewport);
        const std::optional<RayHit> hit = m_bvh.raycast(m_level, ray);
        if (!hit) {
            continue;
        }
        const float radius = dab.radius * sculpt::worldUnitsPerPixelAt(m_camera, hit->point, m_viewport.y);
        if (radius > 0.0f) {
            PaintDab placed;
            placed.centre = hit->point;
            placed.radius = radius;
            placed.strength = dab.strength;
            placed.viewportPixels = m_viewport;
            batch.push_back(placed);
        }
    }
    m_pending.clear();
    return batch.empty() || paintBatch(batch, work);
}

bool GpuPaintStroke::compositeAndDisplay(GpuWork& work) {
    const int tilesPerSide = m_stack.side() / kTileSide;
    for (const TileKey& key : m_dirty) {
        GpuCompositeTile tile;
        tile.outSlot = m_cache.compositeSlot(key, work);
        if (tile.outSlot == kGpuNone) {
            return false;
        }
        m_cache.pin(0, key, true);
        tile.firstLayer = static_cast<uint32_t>(work.compositeLayers.size());
        for (const PaintLayer& layer : m_stack.layers()) {
            if (!layer.visible) {
                continue;
            }
            uint32_t slot = kGpuNone;
            if (layer.id == m_layerId) {
                slot = m_touched.at(key).live;
            } else if (const Tile* cpu = layer.texels.find(key)) {
                slot = m_cache.layerSlot(layer.id, key, cpu, work);
                if (slot == kGpuNone) {
                    return false;
                }
            } else {
                continue;
            }
            work.compositeLayers.push_back({slot, layer.blend, layer.opacity});
        }
        tile.layerCount = static_cast<uint32_t>(work.compositeLayers.size()) - tile.firstLayer;
        work.composites.push_back(tile);
        work.displays.push_back({key.udim, static_cast<int>(key.index) % tilesPerSide,
                                 static_cast<int>(key.index) / tilesPerSide, tile.outSlot});
        Composited& composited = m_composited[key];
        composited.lastBuild = m_build;
        composited.stale = true;
    }
    m_dirty.clear();
    return true;
}

bool GpuPaintStroke::build(GpuWork& work) { return buildWork(work, false); }

bool GpuPaintStroke::finish(GpuWork& work) {
    if (!m_started) {
        return true;
    }
    m_sampler.finish(m_dabs);
    m_pending.insert(m_pending.end(), m_dabs.begin(), m_dabs.end());
    m_dabs.clear();
    return buildWork(work, true);
}

bool GpuPaintStroke::buildWork(GpuWork& work, bool last) {
    if (!m_started) {
        return true;
    }
    if (!collect(std::chrono::milliseconds(0))) {
        return false; // a readback failed: the GPU's copy of the stroke is lost
    }
    ++m_build;
    m_cache.beginWork(work);
    const uint32_t dabsBefore = m_stats.dabs;
    const bool ok = resolve(work) && compositeAndDisplay(work);
    if (ok) {
        settle(work, last);
    }
    work.dabs += m_stats.dabs - dabsBefore;
    work.stampImage = m_stampImage;
    work.stencilImage = m_stencilImage;
    work.projectionImage = m_projectionImage;
    m_cache.endWork(work);
    return ok;
}

void GpuPaintStroke::settle(GpuWork& work, bool last) {
    Pending pending;
    const auto settled = [&](uint32_t lastBuild) { return last || lastBuild + kSettleBuilds <= m_build; };
    for (auto& [key, touched] : m_touched) {
        if (touched.stale && settled(touched.lastBuild)) {
            touched.stale = false;
            pending.layer.push_back(key);
            work.readbackSlots.push_back(touched.live);
        }
    }
    for (auto& [key, composited] : m_composited) {
        if (composited.stale && settled(composited.lastBuild)) {
            composited.stale = false;
            pending.composite.push_back(key);
            work.readbackSlots.push_back(m_cache.compositeSlot(key, work));
        }
    }
    if (!last && work.readbackSlots.empty()) {
        return;
    }
    pending.readback = std::make_shared<GpuReadback>();
    work.readback = pending.readback;
    work.readbackAsync = !last;
    m_readbacks.push_back(std::move(pending));
}

bool GpuPaintStroke::collect(std::chrono::milliseconds wait) {
    const std::size_t tileBytes = m_cache.tileBytes();
    while (!m_readbacks.empty()) {
        Pending& front = m_readbacks.front();
        const GpuReadback::State state =
            wait.count() > 0 ? front.readback->wait(wait) : front.readback->state();
        if (state == GpuReadback::State::Pending) {
            m_lost = m_lost || wait.count() > 0;
            return wait.count() == 0; // not back yet (waiting: it timed out)
        }
        if (state == GpuReadback::State::Failed) {
            // A job refused for the budget is not lost: the stroke goes on on the CPU saying so.
            m_lost = front.readback->failure() != GpuReadback::Failure::Budget;
            return false;
        }
        const std::vector<std::byte>& bytes = front.readback->bytes();
        // Each tile's copy is its own: on the pool, after allocating here.
        std::vector<Tile*> targets;
        const auto target = [&](std::unique_ptr<Tile>& tile) {
            if (!tile) {
                tile = std::make_unique<Tile>(m_stack.format());
            }
            targets.push_back(tile.get());
        };
        for (const TileKey& key : front.layer) {
            target(m_touched.at(key).after);
        }
        for (const TileKey& key : front.composite) {
            target(m_composited.at(key).after);
        }
        const auto copy = [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                void* out = nullptr;
                if (auto* u8 = targets[i]->uint8Samples()) {
                    out = u8->data();
                } else if (auto* u16 = targets[i]->uint16Samples()) {
                    out = u16->data();
                } else if (auto* f32 = targets[i]->floatSamples()) {
                    out = f32->data();
                }
                std::memcpy(out, bytes.data() + i * tileBytes, tileBytes);
            }
        };
        if (m_pool != nullptr) {
            m_pool->parallelFor(targets.size(), 16, copy);
        } else {
            copy(0, targets.size());
        }
        m_readbacks.pop_front();
    }
    return true;
}

std::unique_ptr<PaintStrokeDelta> GpuPaintStroke::apply(std::string label) {
    // Which tiles changed (on the pool), then the record and the document here.
    std::vector<const TileKey*> keys;
    std::vector<Touched*> touchedTiles;
    for (auto& [key, touched] : m_touched) {
        keys.push_back(&key);
        touchedTiles.push_back(&touched);
    }
    std::vector<uint8_t> same(keys.size(), 0);
    const auto compare = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            same[i] = sameContent(m_layer->texels.find(*keys[i]), touchedTiles[i]->after.get()) ? 1 : 0;
        }
    };
    if (m_pool != nullptr) {
        m_pool->parallelFor(keys.size(), 16, compare);
    } else {
        compare(0, keys.size());
    }
    // The record and the document: tiles allocated here, their bytes copied on the pool (each
    // key's copies by one thread: the before first, then the layer's tile overwritten).
    std::vector<TileChange> changes;
    struct Copy {
        const Tile* from;
        Tile* to;
    };
    std::vector<Copy> befores;
    std::vector<Copy> afters;
    m_dropped.clear();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const TileKey& key = *keys[i];
        const Tile* before = m_layer->texels.find(key);
        if (same[i] != 0) {
            // As PaintStroke::finish: unchanged tiles are not in the record. One the layer
            // did not hold was composited with an empty tile of the layer (which can move a
            // float composite by a rounding); the layer still does not hold it, so its
            // composite is the one from before the stroke, which the document still has.
            if (before == nullptr) {
                m_dropped.push_back(key);
            }
            continue;
        }
        auto beforeCopy = before != nullptr ? std::make_unique<Tile>(m_stack.format()) : nullptr;
        changes.push_back({key, std::move(beforeCopy), std::move(touchedTiles[i]->after)});
        if (before != nullptr) {
            befores.push_back({before, changes.back().before.get()});
        }
        afters.push_back({changes.back().after.get(), &m_layer->texels.obtain(key)});
    }
    std::vector<Copy> composites;
    for (auto& [key, composited] : m_composited) {
        if (std::binary_search(m_dropped.begin(), m_dropped.end(), key) || !composited.after) {
            continue;
        }
        // As ChannelStack::updateComposite: a key no visible layer holds has no composite tile.
        const bool held =
            std::any_of(m_stack.layers().begin(), m_stack.layers().end(),
                        [&](const PaintLayer& l) { return l.visible && l.texels.find(key) != nullptr; });
        if (held) {
            composites.push_back({composited.after.get(), &m_stack.obtainComposite(key)});
        } else {
            m_stack.putComposite(key, nullptr);
        }
    }
    const auto copyAll = [&](std::vector<Copy>& copies) {
        const auto chunk = [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                *copies[i].to = *copies[i].from;
            }
        };
        if (m_pool != nullptr) {
            m_pool->parallelFor(copies.size(), 16, chunk);
        } else {
            chunk(0, copies.size());
        }
    };
    copyAll(befores); // before the layer's tiles are overwritten
    copyAll(afters);
    copyAll(composites);
    release(); // the GPU state is the document's now; the slots go back to the cache
    if (changes.empty()) {
        return nullptr;
    }
    return std::make_unique<PaintStrokeDelta>(m_stack, m_layerId, std::move(changes), std::move(label));
}

void GpuPaintStroke::abandon() {
    release();
    // Its slots hold paint the document never got, and after a refused job what the GPU holds
    // is not known: the cache starts over with new pools (the engine drops the old ones).
    m_cache.reset();
}

void GpuPaintStroke::release() {
    for (const auto& [key, touched] : m_touched) {
        if (touched.start != kGpuNone) {
            m_cache.releaseScratch(touched.start);
        }
    }
    m_cache.unpinAll();
    m_cache.releaseMasks();
    m_touched.clear();
    m_dirty.clear();
    m_composited.clear();
    m_readbacks.clear();
    m_started = false;
}

std::vector<TileKey> GpuPaintStroke::touchedKeys() const {
    std::vector<TileKey> keys;
    for (const auto& [key, touched] : m_touched) {
        keys.push_back(key);
    }
    return keys;
}

} // namespace cumadh::paint
