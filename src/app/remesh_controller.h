#pragma once

// Mesh > Remesh… (PRD M5 "QuadriFlow integration" and "Project multires detail from old
// mesh onto new remeshed base"; ADR-024). Cumadh extension, PRD M5: Mudbox has no remesher.
//
// The dialog (remesh_dialog.h), then, when the model has paint, sculpt layers or levels
// above the source level, a question saying what the remesh does to them (scripted runs do
// not ask). The source level is copied under the viewport's mesh lock and remeshed on a
// worker with progress and Cancel (background_job.h; window-modal, so the window takes no
// strokes or commands meanwhile; ARCHITECTURE §7 "remesh ... cancellable jobs with
// progress"), within the levels' memory budget less what the old mesh and the history hold.
// The model's guide curves (ADR-026), when the dialog says to follow them, are evaluated on
// the source level with the copy and go to the remesher with the options.
// The new mesh then goes in through LevelController::runMeshCommand as one undoable step
// (remesh/remesh_command.h): the level worker swaps the meshes under the lock, the shown
// level is uploaded whole. The object's paint is taken off with it (the new mesh has no
// UVs) and kept by the command; undo and redo swap it back and forth (the history-step
// hook). Like map extraction, it is refused while a stroke, a level command, undo or redo,
// or a project job runs, and on a source level waiting to be re-smoothed.

#include "app/remesh_dialog.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <cstdint>
#include <functional>

class QWidget;

namespace cumadh {
class Command;
struct SceneObject;
} // namespace cumadh

namespace cumadh::app {

class BackgroundJob;
class LevelController;
class ObjectsDock;
class PaintController;
class VulkanViewport;

class RemeshController final : public QObject {
    Q_OBJECT

  public:
    RemeshController(QWidget* window, VulkanViewport* viewport, ObjectsDock* objects, LevelController* levels,
                     PaintController* paint, std::function<QString()> refusal);

    // Opens the dialog (window-modal, not blocking); its Remesh button runs the remesh.
    void showDialog();
    // Runs one remesh; finished() reports it. `ask`: put the question above (scripted runs
    // pass false).
    void run(const RemeshRequest& request, bool ask = true);

    bool busy() const { return m_job != nullptr || m_applying; }
    void shutDown();

  signals:
    void message(const QString& text);
    void finished(bool ok, const QString& message);

  private:
    // Swaps the paint a remesh command keeps with its object's (after the command applied,
    // was undone or redone).
    void swapPaint(Command& command);
    void report(bool ok, const QString& text);
    // What the memory budget holds for object beside a remesh of it: its mesh, which stays on
    // the history beside the new one, and the history itself.
    uint64_t heldBeside(const SceneObject& object) const;

    QWidget* m_window;
    VulkanViewport* m_viewport;
    ObjectsDock* m_objects;
    LevelController* m_levels;
    PaintController* m_paint;
    std::function<QString()> m_refusal;
    QPointer<BackgroundJob> m_job;
    bool m_applying = false; // the level worker is putting a new mesh in
};

} // namespace cumadh::app
