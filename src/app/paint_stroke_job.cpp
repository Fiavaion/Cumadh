#include "app/paint_stroke_job.h"

#include "core/math/worker_pool.h"
#include "core/multires/multires_mesh.h"

#include <chrono>
#include <utility>

namespace cre::app {

std::shared_ptr<const paint::UvCoverage> PaintObject::coverageFor(const MultiresMesh& mesh, std::size_t level,
                                                                  int side, WorkerPool* pool) {
    const std::size_t faces = mesh.level(level).faceCount();
    for (const Coverage& coverage : m_coverage) {
        if (coverage.level == level && coverage.faces == faces && coverage.side == side) {
            return coverage.map;
        }
    }
    auto map =
        std::make_shared<const paint::UvCoverage>(paint::UvCoverage::build(mesh.level(level), side, pool));
    m_coverage.push_back({level, faces, side, map});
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
                               VulkanViewport::TexturePatchSink sink)
    : m_object(std::move(object)), m_channel(channel), m_layer(layer), m_mesh(std::move(mesh)),
      m_settings(std::move(settings)), m_camera(camera), m_sink(std::move(sink)) {}

PaintStrokeJob::~PaintStrokeJob() = default;

bool PaintStrokeJob::begin(WorkerPool& pool) {
    m_pool = &pool;
    m_stack = m_object->document.channel(m_channel);
    const std::size_t level = m_mesh->activeLevel();
    const LevelBvh* bvh = m_mesh->levelBvh(level);
    if (m_stack == nullptr || bvh == nullptr || !m_mesh->isCurrent(level)) {
        return false;
    }
    m_coverage = m_object->coverageFor(*m_mesh, level, m_stack->side(), &pool);
    m_stroke = std::make_unique<paint::PaintStroke>(*m_stack, m_layer, m_mesh->level(level), *bvh,
                                                    *m_coverage, m_settings, m_camera, &pool);
    m_stroke->setDeferred(true); // a batch's dabs are resolved together in flush()
    return m_stroke->begin();
}

void PaintStrokeJob::add(const input::PointerSample& sample, Vec2 viewportPixels) {
    if (m_stroke) {
        m_stroke->add(sample, viewportPixels);
    }
}

std::unique_ptr<Command> PaintStrokeJob::finish(std::string label) {
    return m_stroke ? m_stroke->finish(std::move(label)) : nullptr;
}

void PaintStrokeJob::flush(uint64_t sourceNs) {
    if (m_stack == nullptr) {
        return;
    }
    if (m_stroke) {
        m_stroke->resolve(); // the batch's dabs, in one pass where the brush allows
    }
    const auto started = std::chrono::steady_clock::now();
    if (const auto it = m_object->textures.find(m_channel); it != m_object->textures.end()) {
        m_tilesSent += it->second->flush(*m_stack, m_pool, m_sink, sourceNs);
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
    // find = gathering and binning the dab's triangles, brush = preparing and painting its
    // texels, write = compositing and converting the dirty tiles for the GPU (flush).
    sculpt::StrokeStats stats;
    if (m_stroke) {
        const paint::PaintStrokeStats& paint = m_stroke->stats();
        stats.dabs = paint.dabs;
        stats.hits = paint.hits;
        stats.verticesMoved = paint.texelsPainted;
        stats.findMs = paint.findMs;
        stats.brushMs = paint.prepareMs + paint.paintMs;
    }
    stats.writeMs = m_flushMs;
    return stats;
}

} // namespace cre::app
