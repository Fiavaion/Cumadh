#pragma once

// Guide curves in the app (PRD M5 "Guide curves painted on surface -> orientation-field
// constraints"; ADR-026). Cumadh extension, PRD M5: Mudbox has no remesher and no guide curves,
// so no MUDBOX_PARITY section applies.
//
// Mesh > Guide Curves:
//   Draw Guide Curves  a mode, like paint mode: while it is on, a press in the viewport draws
//                      a curve on the object under it (Ctrl at the press erases the curves the
//                      stroke passes within the brush's Size of) instead of sculpting. The
//                      stroke runs on the stroke worker (guide_stroke_job.h, ADR-011) with the
//                      Mirror setting's symmetry (ADR-012), and goes on the history (ADR-010).
//                      Choosing a sculpt brush, or paint mode, turns it off.
//   Clear Guide Curves the current object's curves, as one undoable step.
//   Show Guide Curves  the overlay, on by default.
// The overlay: every visible object's curves on its shown level, as orange lines in the
// viewport (render::Renderer::setGuideLines), lifted off the surface by a hair so the
// surface does not hide them, plus the curve being drawn. Rebuilt when the history changes
// (a curve drawn, erased or cleared, an undo, a sculpt stroke that moved the surface under
// them), when a level is shown and with a new scene; the meshes are read under the mesh
// lock, and a rebuild that cannot get it tries again shortly.
// Mesh > Remesh uses the curves (remesh_controller.h): they are evaluated on the source level
// and handed to the remesher as RemeshOptions::guideCurves.

#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "sculpt/stroke_worker.h"

#include <QObject>
#include <QString>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace cumadh::app {

class LevelController;
class SymmetryController;
class VulkanViewport;

class GuideController final : public QObject {
    Q_OBJECT

  public:
    GuideController(VulkanViewport* viewport, LevelController* levels, SymmetryController* symmetry,
                    QObject* parent);

    bool drawMode() const { return m_drawMode; }
    void setDrawMode(bool on);
    bool showGuides() const { return m_show; }
    void setShowGuides(bool on);

    // The stroke for a press on object `object` (draw, or erase with `erase`), or null with
    // `refusal` set (the level is not shown yet, the object is gone).
    std::unique_ptr<sculpt::WorkerStroke> makeStroke(std::size_t object, const Camera& camera,
                                                     float brushPixels, bool erase, QString* refusal);

    // Clears the current object's guide curves (undoable). False, with a message, if it has
    // none or Cumadh is busy.
    bool clear();

    // The number of curves of object `object` that belong to its base now (0 if none), or
    // nullopt while a worker holds the mesh lock (VulkanViewport::tryLockMeshes).
    std::optional<std::size_t> curveCount(std::size_t object) const;

    // Rebuilds the overlay now (see above).
    void refreshOverlay();

  signals:
    void drawModeChanged(bool on);
    void message(const QString& text);

  private:
    void showPreview(std::vector<Vec3> points);
    void publish();

    VulkanViewport* m_viewport;
    LevelController* m_levels;
    SymmetryController* m_symmetry;
    bool m_drawMode = false;
    bool m_show = true;
    bool m_retryQueued = false;
    std::vector<Vec3> m_lines;   // the objects' curves, as a line list
    std::vector<Vec3> m_preview; // the curve being drawn, as a polyline
};

} // namespace cumadh::app
