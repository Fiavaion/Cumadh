#pragma once

// A paint stroke painted by the GPU (PRD M4 "8 k paint stroke latency <= 32 ms";
// ARCHITECTURE ADR-023). The CPU front half is PaintStroke's (paint_stroke.h), step for
// step: the same sampler, the same ray casts and dab radii, the same faces in the same
// order, the same DabTriangles and bins, the same stamp placements (their random numbers
// drawn in the same order), the same batching (Paint Brush and Paint Erase without a stamp
// resolve a worker batch in one pass). Instead of painting texels it packs each batch or
// dab into a GPU pass (gpu_paint_pass.h) over tile slots it takes from the channel's
// GpuTileCache, and after the passes the composite of every tile they reached and the
// display of those composite tiles: one GpuWork per call of build().
//
// The CPU document is not touched until apply(): the layer keeps the stroke's start, the
// GPU holds the stroke's paint (pinned in the cache). Every tile the stroke paints and every
// composite tile it makes is read back: while the stroke goes on, those the brush has left
// (not painted for kSettleBuilds works), each in the work of a later batch, without anyone
// waiting (GpuWork::readbackAsync; collect() keeps their bytes); at the end (finish) the rest,
// waited for. apply() writes the newest bytes of each into the layer and the composite
// unchanged and returns the undo record (before: the CPU's tile, after: the GPU's), so undo
// and redo are bit-exact against what the GPU held. Pen-up then waits only for the tiles
// under the last dabs (TD-011: it waited for all of them, 80 MB for an 8 k stroke). A stroke
// that cannot go on (no room in the budget, a lost readback) is abandoned with abandon():
// the cache forgets its slots and the document is as at the stroke's start, so the caller
// can paint the same samples with a PaintStroke instead. The tiles the stroke touched but
// never painted that the layer did not hold keep their composite from before the stroke
// (PaintStroke::finish drops them the same way), but the GPU showed them composited with an
// empty tile of the layer: droppedKeys() lists them for the caller to show again.
//
// Threads: the caller is the channel's only writer for the stroke (ADR-011), as for
// PaintStroke; the mesh, BVH, coverage, stack and cache must outlive the stroke.

#include "core/input/pointer_sample.h"
#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "paint/channel_stack.h"
#include "paint/dab_texels.h"
#include "paint/gpu_paint_pass.h"
#include "paint/gpu_tile_cache.h"
#include "paint/gpu_work.h"
#include "paint/paint_delta.h"
#include "paint/paint_settings.h"
#include "paint/paint_stroke.h"
#include "sculpt/dab_alpha.h"
#include "sculpt/falloff_curve.h"
#include "sculpt/stroke_sampler.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace cumadh {
struct Mesh;
class LevelBvh;
class WorkerPool;
} // namespace cumadh

namespace cumadh::paint {

class GpuPaintStroke {
  public:
    GpuPaintStroke(ChannelStack& stack, uint32_t layer, const Mesh& level, const LevelBvh& bvh,
                   const UvCoverage& coverage, const PaintSettings& settings, const Camera& camera,
                   GpuTileCache& cache, WorkerPool* pool = nullptr);

    // As PaintStroke::begin.
    bool begin();
    // Collects the dabs a sample makes final (always deferred: build() paints them).
    void add(const input::PointerSample& sample, Vec2 viewportPixels);
    // One dab placed straight on the surface (tests): as PaintStroke::applyWorldDab.
    void addWorldDab(Vec3 centre, float radius, float strength, Vec2 viewportPixels = {1.0f, 1.0f});
    // The work for the dabs collected since the last call. False: the tile budget is full
    // (the work is unusable; abandon() and paint on the CPU).
    bool build(GpuWork& work);
    // The stroke's last dabs (as build) and the readback of the rest of what it touched.
    bool finish(GpuWork& work);
    // Takes the bytes of the readbacks that have come back, oldest first; with a `wait` above
    // zero, waits up to that long for each. False if one failed or did not come back in time:
    // the stroke must go to the CPU.
    bool collect(std::chrono::milliseconds wait);
    // After finish() and a collect() that waited: the bytes into the document, the undo record (null if
    // nothing changed). The stroke is over.
    std::unique_ptr<PaintStrokeDelta> apply(std::string label);
    // Forgets the stroke's GPU state (see above). The stroke is over.
    void abandon();

    const PaintStrokeStats& stats() const { return m_stats; }
    // Between begin() and apply() or abandon().
    bool active() const { return m_started; }
    // A readback failed or did not come back in time (rather than the budget being full: no
    // room in the cache, or a job the engine refused for the budget).
    bool lost() const { return m_lost; }
    // After apply(): the keys whose display must be shown again from the document (above),
    // ascending.
    const std::vector<TileKey>& droppedKeys() const { return m_dropped; }
    // The keys the stroke touched so far, ascending: what the GPU may have shown with this
    // stroke's paint, so a CPU replay after abandon() must show them again from the document
    // (PaintStrokeJob::fallBack marks them dirty).
    std::vector<TileKey> touchedKeys() const;

  private:
    static constexpr uint32_t kSettleBuilds = 3;
    struct Touched {
        uint32_t live = kGpuNone;    // the layer's tile, painted on the GPU
        uint32_t start = kGpuNone;   // the tile at the stroke's start (capped ops; none: empty)
        uint32_t mask = kGpuNone;    // the stroke mask (capped ops)
        uint32_t lastBuild = 0;      // the work that last painted it
        bool stale = true;           // painted since its last readback was asked for
        std::unique_ptr<Tile> after; // its newest bytes read back
    };
    struct Composited {
        uint32_t lastBuild = 0;
        bool stale = true;
        std::unique_ptr<Tile> after;
    };
    struct Pending {
        std::shared_ptr<GpuReadback> readback;
        std::vector<TileKey> layer;     // its first tiles
        std::vector<TileKey> composite; // then these
    };
    bool buildWork(GpuWork& work, bool last);
    // Asks for the readback of the stale tiles the brush has left (all of them when `last`).
    void settle(GpuWork& work, bool last);

    bool resolve(GpuWork& work);
    bool paintBatch(const std::vector<PaintDab>& batch, GpuWork& work);
    bool paintDab(const sculpt::Dab& dab, GpuWork& work);
    bool paintWorldDab(Vec3 centre, float radius, float strength, Vec3 direction, GpuWork& work);
    // Slots for the tiles of m_triangles, made and recorded on first touch.
    bool touchTiles(GpuWork& work, std::vector<GpuPassTile>& tileSlots);
    bool compositeAndDisplay(GpuWork& work);
    // Gives the stroke's scratch slots and masks back and unpins its tiles.
    void release();
    GpuPassSetup setup(bool batch) const;
    GpuPassDab passDab(const PaintDab& dab) const;

    ChannelStack& m_stack;
    uint32_t m_layerId;
    PaintLayer* m_layer = nullptr;
    const Mesh& m_level;
    const LevelBvh& m_bvh;
    const UvCoverage& m_coverage;
    PaintSettings m_settings;
    Camera m_camera;
    GpuTileCache& m_cache;
    WorkerPool* m_pool;
    std::unique_ptr<PaintOp> m_op; // its traits (accumulates, erases, ...); never paints here
    GpuOp m_gpuOp = GpuOp::Paint;
    sculpt::FalloffLut m_falloff;
    sculpt::StrokeSampler m_sampler;
    sculpt::DabAlpha m_alpha;
    Vec2 m_viewport{1.0f, 1.0f};
    bool m_started = false;
    bool m_seeded = false;
    bool m_lost = false;
    std::vector<sculpt::Dab> m_pending;
    struct WorldDab {
        Vec3 centre;
        float radius = 0.0f;
        float strength = 0.0f;
        Vec2 viewport;
    };
    std::vector<WorldDab> m_worldDabs;
    PaintStrokeStats m_stats;

    std::shared_ptr<const GpuImage> m_stampImage;
    std::shared_ptr<const GpuImage> m_stencilImage;
    std::shared_ptr<const GpuImage> m_projectionImage;
    sculpt::StencilFrame m_stencilFrame;
    sculpt::StencilFrame m_projectionFrame;

    std::map<TileKey, Touched> m_touched;
    std::set<TileKey> m_dirty;                  // touched since the last composite
    std::map<TileKey, Composited> m_composited; // composite tiles the stroke made
    std::deque<Pending> m_readbacks;            // asked for, oldest first
    uint32_t m_build = 0;                       // works built so far
    std::vector<TileKey> m_dropped;

    // Scratch.
    std::vector<sculpt::Dab> m_dabs;
    std::vector<uint32_t> m_faces;
    std::vector<std::vector<uint32_t>> m_dabFaces; // per dab of a batch
    std::vector<uint32_t> m_faceBatch;
    uint32_t m_batchNumber = 0;
    DabTriangles m_triangles;
};

} // namespace cumadh::paint
