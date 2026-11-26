#pragma once

// The mesh commands: the subdivision level commands (MUDBOX_PARITY §7 Levels, §8 Page
// Up/Down and Shift+D, §11 Mesh menu "Add level, Delete level") and the edit history
// (§8 Ctrl+Z / Ctrl+Y; PRD M2 "Undo/redo with level-aware history; memory-capped").
//
// Which object: the one current in the Objects panel (its highlighted row), or the
// first object if the panel has no current row. Cumadh has no object selection yet; when
// M3 brings it, the selected object replaces the panel's current row.
//
// History (ARCHITECTURE §2.5, ADR-010). The controller owns the UndoStack and is the
// only code that calls it, on the UI thread. Adding and deleting levels are commands on
// it (core/undo/level_commands.h), and so is every stroke (the stroke controller hands
// each finished stroke's delta to recordStroke()). Stepping between levels is not. Undo
// and redo run on the worker thread like any other mesh job (a command may re-smooth
// levels or build a BVH, seconds on dense levels): the stack lends the command
// (UndoStack::beginUndo), the worker runs that command alone, holding the viewport's
// mesh lock, and back on the UI thread the stack settles it (finishStep); while it is
// lent the stack refuses every change, clearing included. Afterwards the shown levels
// the command changed are updated on the GPU: patched leaf by leaf when only vertices
// of the shown level moved, uploaded whole when the shown level or the levels
// themselves changed. A new scene clears the history (its commands point into the old
// scene's meshes); the main window refuses a new scene while a job runs, and a history
// that cannot be cleared then is cleared when the job ends. Every change of the
// history is announced by historyChanged() (the stack's listener).
//
// Threads (ARCHITECTURE §7, ADR-006, ADR-011): building a level, re-smoothing, undo and
// redo run on a worker thread, so the window stays responsive; uploading a level runs on
// the render thread (VulkanViewport::showLevel). While either runs the controller is
// busy and refuses further commands (the Mesh menu's and Undo/Redo's actions are
// disabled). One writer per mesh: while a stroke is in progress (setStrokeBusy) every
// command is refused, and the stroke controller refuses strokes while busy() is true.
// The level build writes only levels above the shown one and the BVH of the level
// about to be shown, which nothing else reads; appending the new level happens back on
// the UI thread. The level's BVH is built before its upload because the GPU buffers
// take its vertex order (ADR-009).
//
// Memory (PRD M2 "max level guard with memory estimate"): a level is added only if the
// estimate (MultiresMesh::fitsBudget: the RAM held now, by the levels and by the undo
// history, which may hold a deleted level of gigabytes; the new level and the build's
// transient peak; the new level's GPU buffers) fits the budget. The budget is
// automatic, three quarters of physical RAM and of the GPU's largest device-local
// heap, unless preferences.ini sets multires/memoryBudgetMiB or multires/gpuBudgetMiB.
// A refusal says what the level would need and what the history holds. The history's
// own cap is an eighth of physical RAM (undoBudgetForRam, kHistoryShareOfRam; ADR-010),
// or the undo stack's default of 1 GiB where the platform cannot tell.

#include "core/math/vec.h"
#include "core/multires/memory_estimate.h"
#include "core/undo/undo_stack.h"

#include <QObject>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QThread;
class QWidget;

namespace cumadh {
class MultiresMesh;
class Command;
struct Scene;
} // namespace cumadh

namespace cumadh::app {

class ObjectsDock;
class VulkanViewport;

class LevelController final : public QObject {
    Q_OBJECT

  public:
    // The history's share of physical RAM (ADR-010).
    static constexpr double kHistoryShareOfRam = 0.125;

    LevelController(VulkanViewport* viewport, ObjectsDock* objects, QWidget* dialogParent);
    // shutDown().
    ~LevelController() override;

    // Waits for a job that is still running (closing the window during a long build
    // waits for it: OpenSubdiv cannot be interrupted) and refuses every command from
    // then on. The main window calls it before its children are destroyed. Idempotent.
    void shutDown();

    // The object the commands act on (see above), if the scene has any.
    std::optional<std::size_t> targetObject() const;
    bool busy() const { return m_busy; }
    // Nothing (a job, a stroke, closing) would refuse a command now.
    bool idle() const { return !m_busy && !m_shutDown && !(m_strokeBusy && m_strokeBusy()); }
    // Tells the controller whether a stroke owns a mesh now (the stroke controller).
    void setStrokeBusy(std::function<bool()> strokeBusy) { m_strokeBusy = std::move(strokeBusy); }
    // True, with a status message saying why, when a job or a stroke runs (or the window
    // is closing): a command must not even read the mesh then (a job may be writing it).
    bool refuseWhileBusy();

    // "Mesh: level 2 of 0-4" for the target object, for the status bar and panel.
    QString indicatorText() const;

    void addLevel();
    void stepUp();
    void stepDown();
    // Undoable (Ctrl+Z), so they no longer ask first.
    void deleteHighestLevel();
    void deleteLowerLevels();

    // ---- Sculpt layers (MUDBOX_PARITY §7, ADR-013) ----
    // Runs a layer command (core/undo/layer_commands.h) on object `object`'s mesh: its
    // redo() on the worker under the mesh lock, like an undo, and the patch of the BVH
    // leaves it dirtied built there too and sent straight to the render thread (its
    // latency measured from this call); then, back here, the command goes on the
    // history and `then(applied)` runs (applied false: refused while busy, or the
    // command did not apply, e.g. a merge into a locked layer). `done` is the status
    // message after it applied.
    void runLayerCommand(std::size_t object, std::unique_ptr<Command> command, QString done,
                         std::function<void(bool applied)> then = nullptr);

    // ---- Paint (ADR-019, the M4 paint slice) ----
    // Paint commands and paint strokes run here like the others; afterwards the paint
    // they changed must reach the GPU. `flush` is asked on the UI thread for each job and
    // returns what that job runs on the worker, under the mesh lock, after its command
    // (redo, undo or a layer command): the paint controller's flush of every object's
    // dirty paint tiles (paint_controller.h). May stay unset.
    void setPaintFlush(std::function<std::function<void(uint64_t sourceNs)>()> flush) {
        m_paintFlush = std::move(flush);
    }

    // ---- Whole-mesh commands (Mesh > Remesh, ADR-024) ----
    // Runs `command` (one that replaces object `object`'s mesh whole, remesh/
    // remesh_command.h) as a layer command runs: its redo() on the worker under the mesh
    // lock. Back here, `applied(command)` runs (before the command goes on the history: the
    // remesh controller takes the object's paint off there), then the command goes on the
    // history and the object's active level is uploaded whole, and `then(recorded)` runs.
    // Refused, with `then(false)`, while busy.
    void runMeshCommand(std::size_t object, std::unique_ptr<Command> command, QString done,
                        std::function<void(Command&)> applied, std::function<void(bool recorded)> then);
    // Runs on the UI thread after each undo or redo, with its command and whether it was
    // undone, before the GPU is brought up to date: for what the app keeps beside a command
    // (a remesh's paint, ADR-024). May stay unset.
    void setHistoryStepHook(std::function<void(Command&, bool undone)> hook) {
        m_historyStepHook = std::move(hook);
    }

    // ---- History ----
    // Records a stroke the stroke worker applied (UI thread, after it finished).
    void recordStroke(std::unique_ptr<Command> stroke);
    void undo();
    void redo();
    // Whether undo()/redo() would act now, and the Edit menu text for them ("Undo
    // Sculpt Stroke"). Read only while not busy.
    bool canUndo() const;
    bool canRedo() const;
    QString undoText() const;
    QString redoText() const;
    const UndoStack& history() const { return m_history; }
    // Marks the history's current state as the saved one (File > Save, ADR-020): the
    // project is unmodified until the history moves away from it. Call only while idle.
    void markSaved() { m_history.setClean(); }

    // A scripted edit of the active level: the vertices to move and their new positions
    // (parallel), written into the base detail or a sculpt layer of the level.
    struct ScriptedEdit {
        std::vector<uint32_t> vertices;
        std::vector<Vec3> positions;
        uint32_t layer = 0; // kBaseDetail
    };
    // Moves the target object's active level as `edit` says (it gets the mesh and the
    // active level's index) and shows the result. Recorded in the history like a stroke
    // (a StrokeRecorder records the old values first, CLAUDE.md "All mesh edits go
    // through the undo system"), so it can be undone. A stand-in for sculpting that
    // `cumadh --smoke-multires` uses to make exact edits. False if busy, there is no object
    // or the level is stale.
    bool
    editActiveLevel(const std::function<ScriptedEdit(const MultiresMesh& mesh, std::size_t level)>& edit);

    // The budget adding a level must fit (see above).
    MemoryBudget budget() const;
    // Replaces the automatic/preferences budget (smoke tests); nullopt restores it.
    void setBudgetOverride(std::optional<MemoryBudget> budget) { m_budgetOverride = budget; }

  signals:
    // The target object's levels or active level may have changed.
    void levelsChanged();
    void busyChanged(bool busy);
    // The history changed (a command recorded, undone or redone, or the history cleared).
    void historyChanged();
    // A short report for the status bar: done, refused, or failed and why.
    void message(const QString& text);
    // Adding a level was refused by the memory budget (also shown in a message box).
    void refused(const QString& text);

  private:
    // Runs `work` on a worker thread; `then` gets its error (empty on success) back on
    // the UI thread. The controller is busy from here until `then` returns.
    void runInBackground(std::function<QString()> work, std::function<void(const QString& error)> then);
    // Uploads and switches to `level` of object `index` (building its BVH on the worker
    // first if it has none); `then` runs after, on success.
    void show(std::size_t index, std::size_t level, std::function<void()> then = nullptr);
    void upload(std::size_t index, std::size_t level, std::function<void()> then);
    // After a command that changed what object `object`'s GPU buffers are made of (a
    // remesh's new topology, Auto UV's new display vertices): uploads its shown level
    // whole, then shows `done` and calls `then(recorded)`. Shared by runMeshCommand and
    // runLayerCommand.
    void uploadWhole(std::size_t object, const QString& done, const std::function<void(bool)>& then,
                     bool recorded);
    // Undo (back) or redo, on the worker; then refreshes the GPU.
    void stepHistory(bool back);
    MultiresMesh* targetMesh(std::size_t* index) const;
    QString objectName(std::size_t index) const;
    void setBusy(bool busy);
    void fail(const QString& text);

    VulkanViewport* m_viewport;
    ObjectsDock* m_objects;
    QWidget* m_dialogParent;
    QThread* m_worker = nullptr;
    bool m_busy = false;
    bool m_shutDown = false;
    bool m_clearWhenIdle = false; // a new scene arrived while a command was lent
    std::function<bool()> m_strokeBusy;
    std::function<std::function<void(uint64_t)>()> m_paintFlush;
    std::function<void(Command&, bool)> m_historyStepHook;
    std::optional<MemoryBudget> m_budgetOverride;
    UndoStack m_history;
};

// The Edit menu name of a command (its core label, translated): "Sculpt Stroke",
// "Add Level".
QString commandText(const Command& command);

} // namespace cumadh::app
