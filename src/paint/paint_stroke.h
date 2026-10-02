#pragma once

// One paint stroke, from pointer samples to texels (PRD M4 "paint uses same stroke
// pipeline and falloff curves"; ARCHITECTURE §3; ADR-019). The sculpt pipeline's front
// half and its world mapping are reused as they are:
//
//   samples   sculpt::StrokeSampler: steady stroke, smoothing, spacing, pressure (§3)
//   ray       through the dab's pixel from the camera the stroke started with
//   hit       the level's BVH ray cast (a dab off the surface paints nothing)
//   radius    the dab's screen radius in world units at the hit (§3 "Size is in screen
//             pixels"), as sculpt::worldUnitsPerPixelAt
//   faces     every face whose box meets the dab's sphere (face_gather.h)
//   texels    the faces' UV triangles rasterised, plus the seam padding (dab_texels.h)
//   weight    falloffLUT(d / r) x dab strength (Strength / 100 x pressure curve) x
//             stamp x stencil (sculpt::DabAlpha::factorAt, §5) x the op's factor,
//             with d the distance from the dab's centre to the texel's surface point
//   paint     the brush's operator per texel (ops/paint_op.h): accumulating (Airbrush)
//             or capped by the stroke mask (every other brush)
//   record    each tile the stroke touches is copied before its first write, and again
//             (its "after") by recordAfters() once a batch has written it, so the undo
//             record (paint_delta.h) grows with the stroke: finish() only copies the
//             tiles of its last dabs and keeps the changed ones, instead of copying every
//             touched tile at pen-up (16-24 ms for an 8 k stroke, ADR-019)
//
// A dab's tiles are shared out over the pool (one tile per task, each written by one
// thread from its own data, in a fixed order), so the bits do not depend on the thread
// count (tested). The stroke marks the tiles it writes dirty in the stack; its owner
// calls ChannelStack::updateComposite between batches (as the sculpt worker builds its
// patches) and uploads what it returns.
//
// Freeze (§7) does not mask paint: the freeze mask is per vertex of a sculpt level, and
// Mudbox's paint tools ignore it as far as MUDBOX_PARITY says; symmetry for paint comes
// with the paint tool tray (docs/STATUS.md).
//
// Threads: the caller is the layer's only writer for the stroke's duration (ADR-011);
// the mesh, BVH, coverage and stack must outlive the stroke.

#include "core/input/pointer_sample.h"
#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "paint/channel_stack.h"
#include "paint/dab_texels.h"
#include "paint/ops/paint_op.h"
#include "paint/paint_delta.h"
#include "paint/paint_settings.h"
#include "sculpt/dab_alpha.h"
#include "sculpt/falloff_curve.h"
#include "sculpt/stroke_sampler.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cre {
struct Mesh;
class LevelBvh;
class WorkerPool;
} // namespace cre

namespace cre::paint {

struct PaintStrokeStats {
    uint32_t dabs = 0;          // dabs the sampler produced (or applyWorldDab calls)
    uint32_t hits = 0;          // dabs that reached at least one texel
    uint64_t texelsPainted = 0; // texel visits with a weight above 0, summed over dabs
    // Milliseconds of each dab that hit: gathering faces, building and binning their
    // triangles, and painting the texels.
    std::vector<float> dabMilliseconds;
    // The same summed by phase: faces gathered and triangles binned; tiles copied for
    // undo and allocated (and the op's preparation); texels painted on the pool.
    double findMs = 0.0;
    double prepareMs = 0.0;
    double paintMs = 0.0;
};

class PaintStroke : private StrokeStartTiles {
  public:
    // A stroke on layer `layer` of `stack`, over `level` (with UVs) whose BVH is `bvh`
    // and UV coverage `coverage` (built at the stack's side), seen through `camera`.
    PaintStroke(ChannelStack& stack, uint32_t layer, const Mesh& level, const LevelBvh& bvh,
                const UvCoverage& coverage, const PaintSettings& settings, const Camera& camera,
                WorkerPool* pool = nullptr);
    ~PaintStroke() override;

    // False, and nothing will be painted, if the layer refuses paint (gone, hidden or
    // locked), the level has no UVs, or the coverage was built at another side.
    bool begin();
    // The next pointer sample, with the viewport's size in pixels when it was recorded;
    // paints the dabs that became final.
    void add(const input::PointerSample& sample, Vec2 viewportPixels);
    // One dab placed straight on the surface: centre, radius in world units, strength
    // 0..1 (tests, and symmetry's mirrored dabs later).
    void applyWorldDab(Vec3 centre, float radius, float strength, Vec2 viewportPixels = {1.0f, 1.0f});
    // Copies the tiles written since the last call as the undo record's afters (on the
    // pool). The stroke worker calls it after each batch; calling it never changes the
    // record finish() returns, only when its copies are made.
    void recordAfters();
    // Paints the remaining dabs and ends the stroke: the undo record of the tiles it
    // changed, or null if it changed none.
    std::unique_ptr<PaintStrokeDelta> finish(std::string label);

    const PaintStrokeStats& stats() const { return m_stats; }

  private:
    struct Touched {
        std::unique_ptr<Tile> before; // null: unallocated when the stroke began
        std::unique_ptr<Tile> after;  // the tile as recordAfters() last copied it
        bool afterStale = false;      // written since that copy
        std::vector<float> mask;      // capped ops: the stroke mask, per texel
    };
    // The tile being written in one dab, prepared on the stroke's thread.
    struct Work {
        Tile* layerTile = nullptr;
        const Tile* before = nullptr;
        float* mask = nullptr;
        uint64_t painted = 0;
    };

    const TiledTexture& texture() const override;
    const Tile* tileAtStrokeStart(TileKey key) const override;

    void applyScreenDab(const sculpt::Dab& dab);
    void paintDab(Vec3 centre, float radius, float strength, Vec3 direction);
    void paintTile(Work& work, std::size_t slot, const PaintDab& dab, TexelScratch& scratch) const;

    ChannelStack& m_stack;
    uint32_t m_layerId;
    PaintLayer* m_layer = nullptr;
    const Mesh& m_level;
    const LevelBvh& m_bvh;
    const UvCoverage& m_coverage;
    PaintSettings m_settings;
    Camera m_camera;
    WorkerPool* m_pool;
    std::unique_ptr<PaintOp> m_op;
    sculpt::FalloffLut m_falloff;
    sculpt::StrokeSampler m_sampler;
    sculpt::DabAlpha m_alpha;
    Vec2 m_viewport{1.0f, 1.0f};
    bool m_started = false;
    bool m_seeded = false;
    PaintStrokeStats m_stats;

    std::map<TileKey, Touched> m_touched;
    std::vector<TileKey> m_stale; // keys whose afterStale is set, in the order they became so

    // Scratch, reused between dabs.
    std::vector<sculpt::Dab> m_dabs;
    std::vector<uint32_t> m_faces;
    DabTriangles m_triangles;
    std::vector<Work> m_work;
};

} // namespace cre::paint
