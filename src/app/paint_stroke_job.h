#pragma once

// One object's paint and a paint stroke on the stroke worker (PRD M4 "paint uses same
// stroke pipeline and falloff curves"; ARCHITECTURE §3; ADR-011, ADR-019).
//
// PaintObject: an object's PaintDocument (a ChannelStack per painted channel), each
// channel's GPU textures (paint_textures.h) and the UV coverage maps its strokes need (one
// per level and texture side, built by the first stroke that needs it: 0.2 s for 1 M faces
// on 16 threads). The paint controller creates it on the UI thread; afterwards its paint
// is changed only by one thread at a time under the mesh lock: the stroke worker (strokes,
// jobs) or the level worker (undo, redo, layer commands), which the controllers never run
// together (ADR-011). Shared, so a worker keeps it alive while it uses it.
//
// PaintStrokeJob: a sculpt::WorkerStroke that runs a paint::PaintStroke on the object's
// active level. The worker gives it the samples in batches; after each batch flush()
// recomposites the tiles the batch dirtied and sends their regions to the render thread
// (render/live_texture.h), the paint counterpart of a sculpt patch.
//
// GPU mode (ADR-023), when the channel's textures are in GPU mode: a paint::GpuPaintStroke
// instead, whose work per batch goes to the render thread as a paint job (paint, composite,
// display on the GPU); finish() posts the last batch with the readback, waits for it
// (PaintChannelTextures::kReadbackWait) and writes it into the document. The job keeps every
// sample: if the GPU cannot go on (the tile budget is full, the readback does not come back),
// the GPU stroke is abandoned and the samples are painted again by a PaintStroke (the
// document still holds the stroke's start), which then finishes the stroke on the CPU; the
// `notice` callback says why.

#include "app/paint_textures.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/scene/camera.h"
#include "paint/channel_stack.h"
#include "paint/gpu_paint_stroke.h"
#include "paint/paint_settings.h"
#include "paint/paint_stroke.h"
#include "paint/uv_coverage.h"
#include "sculpt/stroke_worker.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cumadh {
class LevelBvh;
class MultiresMesh;
class WorkerPool;
} // namespace cumadh

namespace cumadh::app {

struct PaintObject {
    paint::PaintDocument document;
    std::map<paint::PaintChannel, std::unique_ptr<PaintChannelTextures>> textures;

    // The UV coverage of `mesh`'s level `level` at `side` texels per UDIM tile, built (on
    // `pool`) the first time it is asked for, and again once the UVs are new (Auto UV,
    // MultiresMesh::uvGeneration). Writer thread only.
    std::shared_ptr<const paint::UvCoverage> coverageFor(const MultiresMesh& mesh, std::size_t level,
                                                         int side, WorkerPool* pool);
    // Recomposites every channel's dirty tiles and sends them (paint_textures.h). Writer
    // thread only. Returns the number of tiles sent.
    std::size_t flush(WorkerPool* pool, const VulkanViewport::TexturePatchSink& sink, uint64_t sourceNs);
    // Sends every channel's composite again (a render thread started again).
    void resend(WorkerPool* pool, const VulkanViewport::TexturePatchSink& sink);

  private:
    struct Coverage {
        std::size_t level = 0;
        std::size_t faces = 0;
        int side = 0;
        uint64_t uvGeneration = 0;
        std::shared_ptr<const paint::UvCoverage> map;
    };
    std::vector<Coverage> m_coverage;
};

// Why a GPU stroke went on on the CPU (PaintStrokeJob's notice).
enum class PaintFallback { Budget, Lost };

class PaintStrokeJob final : public sculpt::WorkerStroke {
  public:
    PaintStrokeJob(std::shared_ptr<PaintObject> object, paint::PaintChannel channel, uint32_t layer,
                   std::shared_ptr<MultiresMesh> mesh, paint::PaintSettings settings, const Camera& camera,
                   VulkanViewport::TexturePatchSink sink,
                   std::function<void(PaintFallback)> notice = nullptr);
    ~PaintStrokeJob() override;

    bool begin(WorkerPool& pool) override;
    void add(const input::PointerSample& sample, Vec2 viewportPixels) override;
    std::unique_ptr<Command> finish(std::string label) override;
    void flush(uint64_t sourceNs) override;
    sculpt::StrokeStats stats() const override;

    // Per-phase totals of the stroke (benchmark): tiles sent to the GPU, milliseconds
    // compositing and converting them.
    std::size_t tilesSent() const { return m_tilesSent; }
    double flushMs() const { return m_flushMs; }
    // Whether the stroke is (still) painted by the GPU.
    bool onGpu() const { return m_gpuStroke != nullptr; }

  private:
    // Abandons the GPU stroke and paints every sample so far with a PaintStroke instead.
    void fallBack(PaintFallback why);

    std::shared_ptr<PaintObject> m_object;
    paint::PaintChannel m_channel;
    uint32_t m_layer;
    std::shared_ptr<MultiresMesh> m_mesh;
    paint::PaintSettings m_settings;
    Camera m_camera;
    VulkanViewport::TexturePatchSink m_sink;
    WorkerPool* m_pool = nullptr;
    paint::ChannelStack* m_stack = nullptr;
    std::shared_ptr<const paint::UvCoverage> m_coverage;
    // The GPU stroke's cache, declared before the stroke so it outlives it: the channel may
    // replace its own (a renderer restart) while a stroke still holds this one (M4 review F3).
    std::shared_ptr<paint::GpuTileCache> m_cache;
    std::unique_ptr<paint::PaintStroke> m_stroke;
    std::unique_ptr<paint::GpuPaintStroke> m_gpuStroke;
    PaintChannelTextures* m_textures = nullptr; // null: the channel is not shown
    const LevelBvh* m_bvh = nullptr;
    std::function<void(PaintFallback)> m_notice;
    struct Sample {
        input::PointerSample sample;
        Vec2 viewport;
    };
    std::vector<Sample> m_samples; // every sample, for a CPU replay
    std::size_t m_tilesSent = 0;
    double m_flushMs = 0.0;
};

} // namespace cumadh::app
