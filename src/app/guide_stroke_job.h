#pragma once

// Drawing and erasing guide curves on the stroke worker (PRD M5 guide curves, ADR-026; the
// stroke pipeline of ADR-011). Cumadh extension, PRD M5: Mudbox has no guide curves, so no
// MUDBOX_PARITY section applies.
//
// The UI thread records the pen or mouse as for any stroke (stroke_controller.h); this job
// gets the samples in batches on the worker, under the mesh lock, and does the projection:
//   Draw   each sample (and points every few pixels between samples, so a fast stroke stays
//          on the surface) is cast into the object's shown level; a hit becomes a surface
//          anchor (core/multires/guide_curves.h). After each batch the curve so far goes to
//          `preview` (the viewport overlay). At the release the curve, if it has two points,
//          is added to the object's guide curves, with its mirror image when the stroke's
//          symmetry asks for one (ADR-012: World and Local reflect the points across the plane,
//          Tangent and Topological carry them through the topological mirror; either way
//          each lands on the nearest point of the surface). Curves anchored on another base
//          (before a remesh) are replaced, not kept beside it.
//   Erase  (Ctrl at the press) every curve with a point within the brush's screen radius of
//          the stroke (the polyline through its samples) is removed.
// The change is made on the worker and returned as a GuideCurvesCommand
// (core/undo/guide_commands.h) for the history, so it is undone like a sculpt stroke.

#include "core/multires/guide_curves.h"
#include "core/scene/camera.h"
#include "sculpt/stroke_worker.h"
#include "sculpt/symmetry.h"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cumadh {
class LevelBvh;
class MultiresMesh;
} // namespace cumadh

namespace cumadh::app {

class GuideStrokeJob final : public sculpt::WorkerStroke {
  public:
    enum class Mode { Draw, Erase };
    // `guides` and `mesh` share ownership of the scene (VulkanViewport::sharedScene).
    // `eraseRadius`: screen pixels. `preview` is called on the worker with the curve drawn
    // so far, in world space (it must hand it to the UI thread itself).
    GuideStrokeJob(std::shared_ptr<MultiresMesh> mesh, std::shared_ptr<GuideCurves> guides,
                   const Camera& camera, Mode mode, float eraseRadius, sculpt::StrokeSymmetry symmetry,
                   std::function<void(std::vector<Vec3>)> preview);

    bool begin(WorkerPool& pool) override;
    void add(const input::PointerSample& sample, Vec2 viewportPixels) override;
    std::unique_ptr<Command> finish(std::string label) override;
    void flush(uint64_t sourceNs) override;
    sculpt::StrokeStats stats() const override { return m_stats; }

  private:
    // Casts a ray through `pixel` and appends the hit's anchor (Draw).
    void drawAt(Vec2 pixel, Vec2 viewportPixels);
    // The anchor of the surface point nearest `p` on the shown level.
    std::optional<SurfaceAnchor> anchorNear(Vec3 p) const;
    // The mirror image of the curve drawn (empty if the symmetry cannot mirror it).
    GuideCurve mirrored() const;
    std::unique_ptr<Command> finishDraw();
    std::unique_ptr<Command> finishErase();

    std::shared_ptr<MultiresMesh> m_mesh;
    std::shared_ptr<GuideCurves> m_guides;
    Camera m_camera;
    Mode m_mode;
    float m_eraseRadius;
    sculpt::StrokeSymmetry m_symmetry;
    std::function<void(std::vector<Vec3>)> m_preview;

    std::size_t m_level = 0;
    const LevelBvh* m_bvh = nullptr;
    struct Hit {
        SurfaceAnchor anchor;
        Vec3 point;
        uint32_t face = 0;
        std::array<uint32_t, 3> triangle{};
        Vec3 barycentric;
    };
    std::vector<Hit> m_hits;     // Draw: the curve so far
    std::vector<Vec2> m_samples; // the samples' pixels
    std::optional<Vec2> m_last;  // the last pixel cast
    Vec2 m_viewport{1.0f, 1.0f}; // the viewport size of the samples
    std::size_t m_previewed = 0; // points already handed to `preview`
    sculpt::StrokeStats m_stats;
};

} // namespace cumadh::app
