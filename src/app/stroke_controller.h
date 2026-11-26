#pragma once

// Sculpting in the viewport: the UI-thread half of the stroke pipeline (ARCHITECTURE §3,
// §7; ADR-011; CLAUDE.md "Brush strokes are sampled on a worker thread; the UI thread
// only records input events").
//
// The viewport's pointer input is recorded by PointerInputRecorder (pen and mouse, the
// same samples the Tablet Diagnostics panel shows). This controller reads each new
// sample and does no more than decide what it belongs to:
//   - a press of the pen tip or left button starts a stroke unless the navigation
//     scheme binds that button with the modifiers held (navigation keeps priority,
//     MUDBOX_PARITY §2; Maya: Alt+LMB tumbles). Ctrl at the press inverts (§3), Shift
//     smooths with the current size (§3 "Smooth on Shift", §8); with the Freeze brush
//     Ctrl erases the mask, Shift smooths it and Ctrl+Shift inverts it (§3 Freeze row),
//     and the stroke writes no sculpt layer;
//   - moves and the release go to the StrokeWorker's queue with the viewport size and
//     the time they arrived; the worker thread samples dabs, edits the mesh and sends
//     partial GPU updates to the render thread (sculpt/stroke_worker.h);
//   - Alt pressed during a stroke ends it (§2 "Alt pressed mid-stroke ends the stroke").
// The stroke acts on the visible object under the press point, else on the Objects
// panel's current object (a stroke may start off the surface and move onto it).
// When the worker has finished a stroke, its undo record comes back here through a
// queued call and goes on the history (LevelController::recordStroke).
//
// One writer per mesh (ARCHITECTURE §7): no stroke starts while a level command, undo or
// redo is busy, and those (and Import) are refused while a stroke is in progress
// (LevelController::setStrokeBusy, MainWindow::sceneChangeRefused). Strokes queue behind
// each other on the worker, which shares ownership of the scene and the mesh lock
// (ADR-011). A finished stroke's undo record is kept only if its mesh is still shown.
// shutDown() ends and joins the worker; the main window calls it before its children
// are destroyed.
//
// Brush settings: the current brush (one of the 18 of MUDBOX_PARITY §3) and each brush's Size (a
// screen radius in pixels, §3) and Strength (0-100), from its §3 defaults. §8 adjusts
// them by dragging: after "Adjust Brush Size" (B) or "Adjust Brush Strength" (M) the
// next drag in the viewport changes the value by its horizontal motion instead of
// sculpting; Ctrl+middle drag does the same for Size and Ctrl+right drag for Strength
// when the navigation scheme leaves those free.
//
// Stamps and stencils (MUDBOX_PARITY §5): each stroke takes the image of its brush's
// stamp from the stamp library (alpha_shelf.h) and the viewport's stencil
// (stencil_controller.h), decoded on the UI thread and shared with the worker.
//
// Paint mode (paint_controller.h): a press starts a paint stroke instead, a
// sculpt::WorkerStroke the PaintController makes, on the same worker; the brush settings
// these setters change, and the cursor's Size, are then the current paint brush's
// (activePreset), so the Falloff, Stamps and Sculpt Tools panels and B / M edit the brush
// that will paint (MUDBOX_PARITY §4 "Falloff applies identically to sculpt and paint
// tools").
//
// Guide curves (guide_controller.h, ADR-026): while Draw Guide Curves is on, a press draws a
// guide curve (Ctrl: erases curves within the brush's Size) as a sculpt::WorkerStroke on the same
// worker; the curve's undo record joins the history like a stroke's.
//
// The brush cursor (render::BrushCursor): a ring of the current brush's Size follows the
// pen or mouse over the viewport, while hovering and while sculpting. It is hidden while
// the pointer is outside the viewport, while Alt (the navigation modifier, §2) is held
// and while a drag the navigation scheme claims is in progress.

#include "core/input/pointer_sample.h"
#include "sculpt/brush_preset.h"
#include "sculpt/ops/brush_op.h"
#include "sculpt/stroke_worker.h"

#include <QObject>
#include <QPointF>
#include <QString>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace cumadh::app {

class AlphaShelf;
class GuideController;
class LayerController;
class PaintController;
class LevelController;
class StencilController;
class PointerInputRecorder;
class SymmetryController;
class ViewportNavigator;
class VulkanViewport;

class StrokeController final : public QObject {
    Q_OBJECT

  public:
    StrokeController(VulkanViewport* viewport, ViewportNavigator* navigator, PointerInputRecorder* input,
                     LevelController* levels, QObject* parent);
    // Ends a stroke in progress and joins the worker; undo records still queued for
    // this object are dropped.
    ~StrokeController() override;

    // Ends a stroke in progress, waits for the worker to finish every queued stroke,
    // records their undo entries and joins the worker thread. Strokes are refused from
    // then on. Idempotent.
    void shutDown();

    // The Mirror settings each stroke takes (symmetry_controller.h); may stay null.
    void setSymmetry(SymmetryController* symmetry) { m_symmetry = symmetry; }
    // The sculpt layer each stroke writes (layer_controller.h, MUDBOX_PARITY §7); may
    // stay null (strokes then write the base detail). A stroke onto a locked, hidden or
    // transparent layer is refused at the press with a status message.
    void setLayers(LayerController* layers) { m_layers = layers; }
    // Paint mode's strokes and brushes (paint_controller.h); may stay null (no painting).
    void setPaint(PaintController* paint);
    // Guide curve drawing (guide_controller.h, ADR-026): while its draw mode is on, a press
    // draws (Ctrl: erases) guide curves instead of sculpting. May stay null.
    void setGuides(GuideController* guides) { m_guides = guides; }
    // Runs `job` on the stroke worker after everything queued (sculpt::StrokeWorker::run),
    // under the mesh lock: the paint controller's resend.
    void runOnWorker(std::function<void()> job);
    // Where strokes find their stamp image and stencil (MUDBOX_PARITY §5); either may
    // stay null (no stamp image, no stencil).
    void setAlphaSources(AlphaShelf* stamps, StencilController* stencil) {
        m_stamps = stamps;
        m_stencil = stencil;
    }

    sculpt::BrushKind brush() const { return m_brush; }
    void setBrush(sculpt::BrushKind brush);
    const sculpt::BrushPreset& preset(sculpt::BrushKind brush) const {
        return m_presets[static_cast<std::size_t>(brush)];
    }
    // The brush the next stroke uses: the current sculpt brush's, or in paint mode the
    // current paint brush's (see above). The setters below change this one.
    const sculpt::BrushPreset& activePreset() const;
    // The current brush's Size (screen pixels, 1 to BrushPreset::kMaxSize) and Strength
    // (0-100), clamped.
    void setSize(float pixels);
    void setStrength(float strength);
    // The current brush's stroke settings (MUDBOX_PARITY §3 "Steady Stroke (on/off,
    // distance)", "Stamp Spacing"; PRD M2 "stroke smoothing"), clamped to the ranges of
    // sculpt::BrushPreset: spacing as a fraction of the dab radius, the steady stroke's
    // string and the smoothing half width in screen pixels (0: off).
    void setSpacing(float fraction);
    void setSteadyStroke(bool on);
    void setSteadyStrokeDistance(float pixels);
    void setSmoothing(float pixels);
    // The current brush's falloff (MUDBOX_PARITY §4) and pressure mappings (§3).
    void setFalloff(const sculpt::FalloffCurve& curve);
    void setSizeOnPressure(const sculpt::PressureMapping& mapping);
    void setStrengthOnPressure(const sculpt::PressureMapping& mapping);
    // The current brush's stamp options (MUDBOX_PARITY §3 "Use Stamp", §5), clamped to
    // StampOptions' ranges.
    void setStamp(const sculpt::StampOptions& stamp);
    // A brush preset (PRD M3 brush presets): it replaces the settings of the brush it
    // names (BrushPreset::brush), which becomes the current brush. False, with nothing
    // changed, if it names no brush Cumadh has.
    bool applyPreset(const sculpt::BrushPreset& preset);

    // §8 B / M: the next drag in the viewport adjusts Size / Strength.
    void armSizeAdjust();
    void armStrengthAdjust();

    // From a press until the worker has finished the stroke (and every queued one).
    bool strokeInProgress() const { return m_pressed || m_inFlight > 0; }
    // Waits until the worker has finished every stroke (for scripted runs).
    void waitForStrokes();
    // Worker totals over every finished stroke (benchmark).
    struct Totals {
        uint64_t strokes = 0;
        uint64_t batches = 0;
        uint64_t dabs = 0;
        uint64_t hits = 0; // dabs that edited the mesh
        double dabMs = 0.0;
        double patchMs = 0.0;
        uint64_t verticesMoved = 0;   // summed over dabs
        uint64_t patchedVertices = 0; // summed over patches
        // Per phase of the dabs that edited the mesh (sculpt::StrokeStats).
        double findMs = 0.0;
        double brushMs = 0.0;
        double writeMs = 0.0;
        // Parts of dabMs (sculpt::StrokeOutcome, TD-009).
        double lockWaitMs = 0.0;
        double samplesMs = 0.0;
        double finishMs = 0.0;
    };
    const Totals& totals() const { return m_totals; }

  signals:
    void brushChanged(sculpt::BrushKind brush);
    // A setting of the current brush changed (Size, Strength, falloff, pressure).
    void settingsChanged();
    // A stroke began or was finished by the worker (strokeInProgress() may have changed).
    void strokeStateChanged();
    void message(const QString& text);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    enum class Adjust { None, Size, Strength };

    void onRecorded();
    void handle(const input::PointerSample& sample);
    void handleSample(const input::PointerSample& sample, Qt::KeyboardModifiers modifiers);
    bool navigationClaims(uint8_t button, Qt::KeyboardModifiers modifiers) const;
    void beginStroke(const input::PointerSample& sample, Qt::KeyboardModifiers modifiers);
    void enqueue(const input::PointerSample& sample);
    void endStroke();
    void joinWorker();
    void onStrokeFinished(sculpt::StrokeOutcome& outcome);
    sculpt::BrushPreset& currentPreset();
    // A paint stroke on `object` (paint mode); false if it was refused.
    bool beginPaintStroke(std::size_t object, const sculpt::StrokeSettings& sculptSettings);
    // A guide curve stroke on `object` (draw mode); false if it was refused.
    bool beginGuideStroke(std::size_t object, bool erase);
    std::optional<std::size_t> objectUnder(QPointF pixel) const;
    void adjustTo(float x);
    // The brush cursor after `sample`: where it is, and whether navigation hides it.
    void trackCursor(const input::PointerSample& sample, Qt::KeyboardModifiers modifiers);
    // Shows or hides the ring as the state says, with the current brush's Size.
    void updateCursor();

    VulkanViewport* m_viewport;
    ViewportNavigator* m_navigator;
    PointerInputRecorder* m_input;
    LevelController* m_levels;
    SymmetryController* m_symmetry = nullptr;
    LayerController* m_layers = nullptr;
    AlphaShelf* m_stamps = nullptr;
    StencilController* m_stencil = nullptr;
    PaintController* m_paint = nullptr;
    GuideController* m_guides = nullptr;
    std::unique_ptr<sculpt::StrokeWorker> m_worker;

    sculpt::BrushKind m_brush = sculpt::BrushKind::Sculpt;
    std::array<sculpt::BrushPreset, sculpt::kBrushKindCount> m_presets;

    uint64_t m_seen = 0;                                         // samples of the recorder handled
    bool m_pressed = false;                                      // between a stroke's press and its end
    sculpt::BrushKind m_strokeBrush = sculpt::BrushKind::Sculpt; // the brush of that stroke
    std::string m_strokeLabel;                                   // its undo entry's label (the brush id)
    int m_inFlight = 0;                                          // strokes the worker has not finished
    Totals m_totals;

    Adjust m_armed = Adjust::None;     // B or M was pressed
    Adjust m_adjusting = Adjust::None; // a drag is adjusting
    float m_adjustStartX = 0.0f;
    float m_adjustStartValue = 0.0f;

    // The brush cursor.
    QPointF m_cursorAt;          // the pointer's last position, logical pixels
    bool m_cursorInside = false; // the pointer is over the viewport
    bool m_cursorHidden = false; // navigating, or Alt held
};

// Brush names for menus and messages ("Sculpt").
QString brushName(sculpt::BrushKind brush);

} // namespace cumadh::app
