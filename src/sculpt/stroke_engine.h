#pragma once

// One stroke, from pointer samples to mesh edits (ARCHITECTURE §3, the world-space half
// of the stroke pipeline): the StrokeSampler's screen-space dabs, each turned into an
// edit of the active level:
//
//   ray       through the dab's pixel, from the camera the stroke started with
//   hit       the active level's BVH ray cast (a dab off the surface does nothing)
//   radius    the dab's screen radius (MUDBOX_PARITY §3: Size is a radius in screen
//             pixels) in world units at the hit's depth
//   gather    the BVH's vertices within that radius
//   weights   falloffLUT(d / r) x strength x pressure mapping x (1 - freeze), the
//             level's freeze mask (frozen_filter.h, ADR-014)
//   region    the average normal, and neighbour means for Smooth (dab_region.h)
//   alpha     x the stamp under each vertex (the brush's, MUDBOX_PARITY §5) x the
//             stencil at its projected pixel (the viewport's, every brush): dab_alpha.h
//   apply     the brush operator's new positions (sculpt/ops/)
//   record    without the vertices of weight 0 (WriteFilter: fully frozen, or masked
//             by the stamp or the stencil; they move exactly 0.0),
//             StrokeRecorder::recordBefore, then MultiresMesh::setPositions, which stores
//             offsets (in the base detail or the stroke's sculpt layer), records the edit
//             for re-smoothing, marks the BVH leaves dirty and refits their boxes
//
// Latching brushes (Grab, Smear) gather once, at the first dab that hits, and move that
// set for the rest of the stroke. A brush that locksPlane() (Flatten) keeps the first
// hit's plane; one that pressesOnce() (Imprint) applies only the first dab that hits.
// Spray replaces each dab by scatterCount() smaller dabs at random places within it
// (scatter(), below), from a generator seeded by the stroke's first dab, so the same
// stroke sprays the same dabs; the stamp's random rotation, scale and strength come from
// a generator seeded the same way (dab_alpha.h). A stamp with its own spacing replaces
// the brush's (effectiveSpacing, in the sampler). The engine never reads or clears the dirty flags: its
// owner turns them into GPU patches between batches of samples (stroke_worker.h).
//
// Deterministic: the same mesh, camera, settings and samples give the same bits (the
// golden tests of every brush rely on it). Single-threaded; the caller is the mesh's
// one writer for the stroke's duration (ARCHITECTURE §7).

#include "core/bvh/level_bvh.h"
#include "core/input/pointer_sample.h"
#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "core/undo/stroke_delta.h"
#include "sculpt/alpha_image.h"
#include "sculpt/brush_preset.h"
#include "sculpt/dab_alpha.h"
#include "sculpt/dab_region.h"
#include "sculpt/falloff_curve.h"
#include "sculpt/frozen_filter.h"
#include "sculpt/ops/brush_op.h"
#include "sculpt/stroke_sampler.h"
#include "sculpt/symmetry.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cumadh {
class MultiresMesh;
class WorkerPool;
} // namespace cumadh

namespace cumadh::sculpt {

class SymmetricDabs;

struct StrokeSettings {
    BrushKind brush = BrushKind::Sculpt;
    BrushPreset preset = defaultBrushPreset(BrushKind::Sculpt);
    bool invert = false; // MUDBOX_PARITY §3 "Invert (Ctrl while sculpting)", read at the press
    // Shift at the press with the Freeze brush: smooth the mask (§8 "Shift: Smooth while
    // held"; freeze_stroke.h). Other brushes turn Shift into the Smooth brush instead.
    bool smooth = false;
    StrokeSymmetry symmetry; // MUDBOX_PARITY §3 "Mirror"; off by default (symmetry.h)
    // The offsets the stroke writes on its level (MUDBOX_PARITY §7 sculpt layers, ADR-013):
    // the base detail, or the id of a layer of that level, which must accept writes.
    uint32_t layer = kBaseDetail;
    // MUDBOX_PARITY §5 stamps: the image of preset.stamp, decoded by the app. The stamp is
    // used when preset.stamp.enabled and this is set; a stroke without it has no stamp.
    std::shared_ptr<const AlphaImage> stampImage;
    // MUDBOX_PARITY §5 stencils: the viewport's active stencil, which modulates every
    // brush; inactive (no image) by default.
    StrokeStencil stencil;
};

struct StrokeStats {
    uint32_t dabs = 0;          // dabs the sampler produced
    uint32_t hits = 0;          // dabs that edited the mesh
    uint64_t verticesMoved = 0; // summed over dabs
    uint32_t mirroredDabs = 0;  // dabs whose mirror copy moved vertices
    // Symmetry was asked for but cannot mirror on this mesh (e.g. no topological map for
    // its base): the stroke ran without it. Empty otherwise.
    std::string symmetryProblem;
    // Milliseconds per phase, summed over the unmirrored dabs that edited the mesh (the
    // benchmark's per-phase cost; a mirrored dab is timed only whole, by the worker):
    // find = ray cast, gather, falloff and the region scan; brush = the brush's
    // operator; write = the undo record and setPositions (offsets, re-smoothing record,
    // dirty leaves and box refits).
    double findMs = 0.0;
    double brushMs = 0.0;
    double writeMs = 0.0;
};

// The world units one screen pixel spans at `point`'s depth: the conversion of a
// brush's screen radius (MUDBOX_PARITY §3 "Size is in screen pixels") to the surface.
float worldUnitsPerPixelAt(const Camera& camera, Vec3 point, float viewportHeightPixels);

class StrokeEngine {
  public:
    // A stroke on `mesh`'s active level as seen through `camera` (a snapshot: moving the
    // camera during a stroke does not bend it). The mesh must outlive the engine, and so
    // must `pool` (may be null): the threads the stamp and stencil share large dabs with
    // (dab_alpha.h; the same result without).
    StrokeEngine(MultiresMesh& mesh, const StrokeSettings& settings, const Camera& camera,
                 WorkerPool* pool = nullptr);
    ~StrokeEngine();

    // Starts recording. False, and nothing will be written, if the active level is
    // stale or has no BVH, or the stroke's layer refuses writes (locked, hidden, nearly
    // transparent, gone, or asked of the base), or the brush is Freeze (which paints the
    // mask, not positions: freeze_stroke.h).
    bool begin();
    // The next sample of the stroke (as InputRecorder stores them), with the viewport's
    // size in pixels when it was recorded. Applies the dabs that became final.
    void add(const input::PointerSample& sample, Vec2 viewportPixels);
    // Applies the remaining dabs and ends the stroke. The undo record of everything the
    // stroke moved (already applied), or null if it moved nothing. `label` names it in
    // the Edit menu.
    std::unique_ptr<StrokeDelta> finish(std::string label);

    std::size_t level() const { return m_level; }
    const StrokeStats& stats() const { return m_stats; }

  private:
    void applyDabs();
    void applyDab(const Dab& dab);
    // Spray: applies scatterCount() dabs scattered within `dab` (MUDBOX_PARITY §3
    // "Spray: Randomised dabs within radius"): each at a uniformly random point of the
    // dab's disc, with radius 0.25-0.5 and strength 0.5-1 times the dab's.
    void scatter(const Dab& dab);
    // The next number of the stroke's generator, uniform in [0, 1).
    float nextRandom();
    // Latching brushes: gathers and weighs the latched set at `hit`.
    void latch(Vec3 hit, float radius, float strength);
    // The stamp's view of a dab centred at `centre` (dab_alpha.h).
    StampDabGeometry stampGeometry(Vec3 centre, float radius, Vec3 normal, Vec3 direction) const;

    MultiresMesh& m_mesh;
    StrokeSettings m_settings;
    Camera m_camera;
    Vec2 m_viewport{1.0f, 1.0f};
    std::unique_ptr<BrushOp> m_op;
    FalloffLut m_falloff;
    StrokeSampler m_sampler;
    StrokeRecorder m_recorder;
    DabRegion m_region;
    std::size_t m_level = 0;
    bool m_started = false;
    StrokeStats m_stats;

    // Scratch, reused between dabs.
    std::vector<Dab> m_dabs;
    std::vector<GatherHit> m_gathered;
    std::vector<uint32_t> m_vertices;
    std::vector<float> m_weights;
    std::vector<Vec3> m_positions;
    WriteFilter m_written; // the part of a dab's write that may move

    // Latching brushes: the set taken at the first hit, and its average normal.
    bool m_latched = false;
    Vec3 m_anchor;
    Vec3 m_latchedNormal;
    std::vector<Vec3> m_latchedPositions;

    // Brushes that locksPlane(): the first hit's plane.
    bool m_planeLocked = false;
    Vec3 m_lockedOrigin;
    Vec3 m_lockedNormal;

    // Spray's generator (splitmix64), seeded at the stroke's first dab.
    bool m_seeded = false;
    uint64_t m_random = 0;

    // Stamp and stencil factors of the weights (dab_alpha.h).
    DabAlpha m_alpha;

    // Symmetry on: every dab goes through this instead (symmetric_dabs.h).
    std::unique_ptr<SymmetricDabs> m_symmetric;
};

} // namespace cumadh::sculpt
