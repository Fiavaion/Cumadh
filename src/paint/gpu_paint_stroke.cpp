#include "paint/gpu_paint_stroke.h"

#include "core/bvh/level_bvh.h"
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

namespace cre::paint {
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
    for (const PaintDab& dab : batch) {
        m_gathered.clear();
        gatherFaces(m_bvh, m_level, dab.centre, dab.radius, m_gathered);
        for (const uint32_t face : m_gathered) {
            if (m_faceBatch[face] != m_batchNumber) {
                m_faceBatch[face] = m_batchNumber;
                m_faces.push_back(face);
            }
        }
    }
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
    std::vector<GpuPassDab> dabs;
    dabs.reserve(batch.size());
    for (const PaintDab& dab : batch) {
        dabs.push_back(passDab(dab));
    }
    work.passes.emplace_back();
    packPaintPass(setup(true), dabs, m_triangles, slots, m_coverage, {}, work.passes.back());
    m_stats.hits += static_cast<uint32_t>(batch.size());
    const double ms = milliseconds(Clock::now() - started);
    m_stats.findMs += ms;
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
                  clone, work.passes.back());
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
        m_composited.insert(key);
    }
    m_dirty.clear();
    return true;
}

bool GpuPaintStroke::build(GpuWork& work) {
    if (!m_started) {
        return true;
    }
    m_cache.beginWork(work);
    const uint32_t dabsBefore = m_stats.dabs;
    const bool ok = resolve(work) && compositeAndDisplay(work);
    work.dabs += m_stats.dabs - dabsBefore;
    work.stampImage = m_stampImage;
    work.stencilImage = m_stencilImage;
    work.projectionImage = m_projectionImage;
    m_cache.endWork(work);
    return ok;
}

bool GpuPaintStroke::finish(GpuWork& work) {
    if (!m_started) {
        return true;
    }
    m_sampler.finish(m_dabs);
    m_pending.insert(m_pending.end(), m_dabs.begin(), m_dabs.end());
    m_dabs.clear();
    if (!build(work)) {
        return false;
    }
    m_readbackLayer.clear();
    m_readbackComposite.clear();
    for (const auto& [key, touched] : m_touched) {
        m_readbackLayer.push_back(key);
        work.readbackSlots.push_back(touched.live);
    }
    for (const TileKey& key : m_composited) {
        m_readbackComposite.push_back(key);
        work.readbackSlots.push_back(m_cache.compositeSlot(key, work));
    }
    work.readback = std::make_shared<GpuReadback>();
    return true;
}

std::unique_ptr<PaintStrokeDelta> GpuPaintStroke::apply(const std::vector<std::byte>& bytes,
                                                        std::string label) {
    const std::size_t tileBytes = m_cache.tileBytes();
    std::vector<TileChange> changes;
    Tile after(m_stack.format());
    const auto load = [&](std::size_t index, Tile& tile) {
        const std::byte* source = bytes.data() + index * tileBytes;
        if (auto* u8 = tile.uint8Samples()) {
            std::memcpy(u8->data(), source, tileBytes);
        } else if (auto* u16 = tile.uint16Samples()) {
            std::memcpy(u16->data(), source, tileBytes);
        } else if (auto* f32 = tile.floatSamples()) {
            std::memcpy(f32->data(), source, tileBytes);
        }
    };
    std::size_t index = 0;
    std::set<TileKey> dropped; // touched, never painted, and unallocated before
    for (const TileKey& key : m_readbackLayer) {
        load(index++, after);
        const Tile* before = m_layer->texels.find(key);
        if (sameContent(before, &after)) {
            // As PaintStroke::finish: unchanged tiles are not in the record. One the layer
            // did not hold was composited as an empty tile of the layer (which can move a
            // float composite by a rounding); the layer still does not hold it, so its
            // composite is made again without it (by the next flush, dirty).
            if (before == nullptr) {
                dropped.insert(key);
                m_stack.markDirty(key);
            }
            continue;
        }
        changes.push_back({key, before != nullptr ? std::make_unique<Tile>(*before) : nullptr,
                           std::make_unique<Tile>(after)});
        m_layer->texels.put(key, &after);
    }
    for (const TileKey& key : m_readbackComposite) {
        load(index++, after);
        if (dropped.count(key) != 0) {
            continue;
        }
        // As ChannelStack::updateComposite: a key no visible layer holds has no composite tile.
        const bool held =
            std::any_of(m_stack.layers().begin(), m_stack.layers().end(),
                        [&](const PaintLayer& l) { return l.visible && l.texels.find(key) != nullptr; });
        m_stack.putComposite(key, held ? &after : nullptr);
    }
    release(); // the GPU state is the document's now; the slots go back to the cache
    if (changes.empty()) {
        return nullptr;
    }
    return std::make_unique<PaintStrokeDelta>(m_stack, m_layerId, std::move(changes), std::move(label));
}

void GpuPaintStroke::abandon() {
    release();
    m_cache.invalidate(); // its slots hold paint the document never got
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
    m_started = false;
}

std::vector<TileKey> GpuPaintStroke::touchedKeys() const {
    std::vector<TileKey> keys;
    for (const auto& [key, touched] : m_touched) {
        keys.push_back(key);
    }
    return keys;
}

} // namespace cre::paint
