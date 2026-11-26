#pragma once

// A stroke of the Freeze brush (MUDBOX_PARITY §3 table, "Freeze: Paints mask; Ctrl
// erases; Ctrl+Shift invert"; §7 "Freeze: paintable mask"; §8 "Shift: Smooth while
// held"; PRD M3; ADR-014): from pointer samples to writes of the active level's freeze
// mask, as StrokeEngine (stroke_engine.h) goes from samples to positions.
//
// Each dab: the ray through its pixel from the camera the stroke began with, the BVH
// hit, the screen radius in world units at the hit, the vertices within it, and per
// vertex the weight w = falloff(d / r) x strength (with the pressure mapping). Then the
// mask value f of each vertex becomes, by the modifiers held at the press:
//
//   none        f + (1 - f) w        paint: towards frozen
//   Ctrl        f - f w              erase: towards free (§3 "Ctrl erases")
//   Shift       f + (m - f) w        smooth: towards m, the mean of its edge neighbours'
//                                    values (§8 Shift = smooth, here the mask's)
//   Ctrl+Shift  f + (1 - 2f) w       invert: towards 1 - f (§3 "Ctrl+Shift invert")
//
// each clamped to [0, 1] and snapped (snapFreeze), so painting at full weight freezes
// exactly and painting softly reaches 1 in a few passes rather than never.
//
// Stamps and stencils (MUDBOX_PARITY §5 "Stencil modulates any sculpt or paint tool"):
// w is multiplied by the brush's stamp and the viewport's stencil as in StrokeEngine
// (dab_alpha.h). With no region scan here, the stamp lies in the plane facing the
// camera through the hit; a World or Local mirror gather takes the stamp reflected
// (the mirror image), Tangent and Topological partners take their primary's weight.
//
// Symmetry (§3 "Mirror", ADR-012) mirrors the mask as it mirrors a sculpt stroke: World
// and Local gather a second time around the reflected hit point; Tangent and Topological
// give each gathered vertex's topological partner the same weight (a mask needs no
// tangent frames, so both read the map the same way). A vertex both copies reach takes
// the larger weight, once.
//
// Undo: a FreezeRecorder keeps each vertex's value the first time a dab reaches it and
// finish() returns a FreezeDelta of the values that changed. The mask is written through
// MultiresMesh::setFreeze, which marks the BVH leaves dirty, so the stroke worker
// patches the overlay after each batch as it patches positions. Nothing moves.
//
// Deterministic; single-threaded; the caller is the mesh's one writer (ARCHITECTURE §7).

#include "core/bvh/level_bvh.h"
#include "core/input/pointer_sample.h"
#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "core/undo/freeze_commands.h"
#include "sculpt/dab_alpha.h"
#include "sculpt/falloff_curve.h"
#include "sculpt/stroke_engine.h"
#include "sculpt/stroke_sampler.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cumadh {
class MultiresMesh;
struct MirrorMap;
} // namespace cumadh

namespace cumadh::sculpt {

class FreezeStroke {
  public:
    // The mask's update rule, from the modifiers (above).
    enum class Mode : uint8_t { Paint, Erase, Smooth, Invert };
    static Mode modeFor(const StrokeSettings& settings);
    // The new value of a vertex at `f` with weight `w`; `mean` is its neighbours' mean
    // (Smooth only).
    static float update(Mode mode, float f, float w, float mean);

    // A Freeze stroke on `mesh`'s active level seen through `camera` (a snapshot).
    FreezeStroke(MultiresMesh& mesh, const StrokeSettings& settings, const Camera& camera);
    ~FreezeStroke();

    // Starts recording. False, and nothing will be written, if the active level has no
    // BVH.
    bool begin();
    void add(const input::PointerSample& sample, Vec2 viewportPixels);
    // Applies the remaining dabs and ends the stroke: the undo record of the values that
    // changed (already applied), or null.
    std::unique_ptr<FreezeDelta> finish(std::string label);

    std::size_t level() const { return m_level; }
    const StrokeStats& stats() const { return m_stats; }

  private:
    void applyDabs();
    void applyDab(const Dab& dab);
    // Appends (vertex, weight) of the vertices within `radius` of `centre`, the weight
    // times the stamp and stencil as placed (m_alpha).
    void gatherWeights(Vec3 centre, float radius, float strength);
    // m_means[i] = the mean mask value of m_vertices[i]'s edge neighbours.
    void neighbourMeans(const Mesh& level, const LevelBvh& bvh);

    MultiresMesh& m_mesh;
    StrokeSettings m_settings;
    Camera m_camera;
    Mode m_mode;
    Vec2 m_viewport{1.0f, 1.0f};
    FalloffLut m_falloff;
    StrokeSampler m_sampler;
    FreezeRecorder m_recorder;
    DabAlpha m_alpha; // the stamp and stencil factors (dab_alpha.h)
    std::size_t m_level = 0;
    bool m_started = false;
    const MirrorMap* m_map = nullptr; // Tangent, Topological
    StrokeStats m_stats;

    // Scratch, reused between dabs.
    std::vector<Dab> m_dabs;
    std::vector<GatherHit> m_gathered;
    std::vector<uint64_t> m_entries; // (vertex << 32) | weight bits, of every copy
    std::vector<uint32_t> m_vertices;
    std::vector<float> m_weights;
    std::vector<float> m_values;
    std::vector<float> m_means;
    std::vector<uint64_t> m_inDab;   // a bit per level vertex, clear between dabs
    std::vector<uint8_t> m_leafSeen; // a flag per leaf, clear between dabs
    std::vector<uint32_t> m_leaves;
    std::vector<float> m_sum;
    std::vector<uint32_t> m_count;
};

} // namespace cumadh::sculpt
