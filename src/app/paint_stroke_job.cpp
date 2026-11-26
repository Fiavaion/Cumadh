#include "app/paint_stroke_job.h"

#include "core/math/worker_pool.h"
#include "core/multires/multires_mesh.h"

#include <spdlog/spdlog.h>

#include <chrono>
#include <utility>

namespace cumadh::app {

std::shared_ptr<const paint::UvCoverage> PaintObject::coverageFor(const MultiresMesh& mesh, std::size_t level,
                                                                  int side, WorkerPool* pool) {
    const std::size_t faces = mesh.level(level).faceCount();
    const uint64_t generation = mesh.uvGeneration();
    // Coverage of older UVs is never asked for again.
    std::erase_if(m_coverage, [generation](const Coverage& c) { return c.uvGeneration != generation; });
    for (const Coverage& coverage : m_coverage) {
        if (coverage.level == level && coverage.faces == faces && coverage.side == side) {
            return coverage.map;
        }
    }
    auto map =
        std::make_shared<const paint::UvCoverage>(paint::UvCoverage::build(mesh.level(level), side, pool));
    m_coverage.push_back({level, faces, side, generation, map});
    return map;
}

std::size_t PaintObject::flush(WorkerPool* pool, const VulkanViewport::TexturePatchSink& sink,
                               uint64_t sourceNs) {
    std::size_t sent = 0;
    for (auto& [channel, channelTextures] : textures) {
        if (paint::ChannelStack* stack = document.channel(channel)) {
            sent += channelTextures->flush(*stack, pool, sink, sourceNs);
        }
    }
    return sent;
}

void PaintObject::resend(WorkerPool* pool, const VulkanViewport::TexturePatchSink& sink) {
    for (auto& [channel, channelTextures] : textures) {
        if (const paint::ChannelStack* stack = document.channel(channel)) {
            channelTextures->resend(*stack, pool, sink);
        }
    }
}

PaintStrokeJob::PaintStrokeJob(std::shared_ptr<PaintObject> object, paint::PaintChannel channel,
                               uint32_t layer, std::shared_ptr<MultiresMesh> mesh,
                               paint::PaintSettings settings, const Camera& camera,
                               VulkanViewport::TexturePatchSink sink,
                               std::function<void(PaintFallback)> notice)
    : m_object(std::move(object)), m_channel(channel), m_layer(layer), m_mesh(std::move(mesh)),
      m_settings(std::move(settings)), m_camera(camera), m_sink(std::move(sink)),
      m_notice(std::move(notice)) {}

PaintStrokeJob::~PaintStrokeJob() = default;

bool PaintStrokeJob::begin(WorkerPool& pool) {
    m_pool = &pool;
    m_stack = m_object->document.channel(m_channel);
    const std::size_t level = m_mesh->activeLevel();
    m_bvh = m_mesh->levelBvh(level);
    if (m_stack == nullptr || m_bvh == nullptr || !m_mesh->isCurrent(level)) {
        return false;
    }
    m_coverage = m_object->coverageFor(*m_mesh, level, m_stack->side(), &pool);
    if (const auto it = m_object->textures.find(m_channel); it != m_object->textures.end()) {
        m_textures = it->second.get();
    }
    if (m_textures != nullptr && m_textures->gpu()) {
        m_cache = m_textures->cache(); // kept alive for the stroke (M4 review F3)
        m_gpuStroke =
            std::make_unique<paint::GpuPaintStroke>(*m_stack, m_layer, m_mesh->level(level), *m_bvh,
                                                    *m_coverage, m_settings, m_camera, *m_cache, &pool);
        return m_gpuStroke->begin();
    }
    m_stroke = std::make_unique<paint::PaintStroke>(*m_stack, m_layer, m_mesh->level(level), *m_bvh,
                                                    *m_coverage, m_settings, m_camera, &pool);
    m_stroke->setDeferred(true); // a batch's dabs are resolved together in flush()
    return m_stroke->begin();
}

void PaintStrokeJob::add(const input::PointerSample& sample, Vec2 viewportPixels) {
    if (m_gpuStroke) {
        m_samples.push_back({sample, viewportPixels});
        m_gpuStroke->add(sample, viewportPixels);
    } else if (m_stroke) {
        m_stroke->add(sample, viewportPixels);
    }
}

void PaintStrokeJob::fallBack(PaintFallback why) {
    spdlog::warn("A paint stroke goes on on the CPU ({})",
                 why == PaintFallback::Budget ? "the GPU paint budget is full" : "the GPU readback was lost");
    // The GPU may have shown the stroke's paint on these tiles; the replay below dirties only
    // those it paints, so the rest are shown again from the document too (M4 review F4).
    const std::vector<paint::TileKey> shown = m_gpuStroke->touchedKeys();
    m_gpuStroke->abandon();
    m_gpuStroke.reset();
    m_cache.reset();
    for (const paint::TileKey& key : shown) {
        m_stack->markDirty(key);
    }
    const std::size_t level = m_mesh->activeLevel();
    m_stroke = std::make_unique<paint::PaintStroke>(*m_stack, m_layer, m_mesh->level(level), *m_bvh,
                                                    *m_coverage, m_settings, m_camera, m_pool);
    m_stroke->setDeferred(true);
    if (m_stroke->begin()) {
        for (const Sample& sample : m_samples) {
            m_stroke->add(sample.sample, sample.viewport);
        }
        m_stroke->resolve();
    }
    m_samples.clear();
    if (m_notice) {
        m_notice(why);
    }
}

std::unique_ptr<Command> PaintStrokeJob::finish(std::string label) {
    if (m_gpuStroke) {
        paint::GpuWork work;
        if (!m_gpuStroke->finish(work)) {
            fallBack(m_gpuStroke->lost() ? PaintFallback::Lost : PaintFallback::Budget);
        } else {
            m_textures->post(m_textures->job(std::move(work)), 0);
            if (m_gpuStroke->collect(PaintChannelTextures::kReadbackWait)) {
                std::unique_ptr<Command> delta = m_gpuStroke->apply(std::move(label));
                m_textures->show(*m_stack, m_gpuStroke->droppedKeys(), 0);
                return delta;
            }
            fallBack(m_gpuStroke->lost() ? PaintFallback::Lost : PaintFallback::Budget);
        }
    }
    return m_stroke ? m_stroke->finish(std::move(label)) : nullptr;
}

void PaintStrokeJob::flush(uint64_t sourceNs) {
    if (m_stack == nullptr) {
        return;
    }
    const auto started = std::chrono::steady_clock::now();
    if (m_gpuStroke && m_gpuStroke->active()) {
        paint::GpuWork work;
        if (m_gpuStroke->build(work)) {
            work.sourceNs = sourceNs;
            m_tilesSent += work.composites.size();
            if (!work.empty()) {
                m_textures->post(m_textures->job(std::move(work)), sourceNs);
            }
            m_flushMs +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            return;
        }
        fallBack(m_gpuStroke->lost() ? PaintFallback::Lost : PaintFallback::Budget);
    }
    if (m_stroke) {
        m_stroke->resolve(); // the batch's dabs, in one pass where the brush allows
    }
    if (m_textures != nullptr) {
        m_tilesSent += m_textures->flush(*m_stack, m_pool, m_sink, sourceNs);
    } else {
        m_stack->updateComposite(m_pool); // a channel no material shows (Opacity, Incandescence)
    }
    m_flushMs +=
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    if (m_stroke) {
        m_stroke->recordAfters(); // after the GPU has its patch: the undo record grows per batch
    }
}

sculpt::StrokeStats PaintStrokeJob::stats() const {
    // The sculpt statistics' fields, read the paint way (the benchmark names them so):
    // find = gathering and binning the dab's triangles (on the GPU path: all the CPU's
    // work for a dab), brush = preparing and painting its texels, write = compositing and
    // converting the dirty tiles for the GPU, or building the GPU job (flush).
    sculpt::StrokeStats stats;
    const paint::PaintStrokeStats* paint = nullptr;
    if (m_stroke) {
        paint = &m_stroke->stats();
    } else if (m_gpuStroke) {
        paint = &m_gpuStroke->stats();
    }
    if (paint != nullptr) {
        stats.dabs = paint->dabs;
        stats.hits = paint->hits;
        stats.verticesMoved = paint->texelsPainted;
        stats.findMs = paint->findMs;
        stats.brushMs = paint->prepareMs + paint->paintMs;
    }
    stats.writeMs = m_flushMs;
    return stats;
}

} // namespace cumadh::app
