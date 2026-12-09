#pragma once

// Mesh > Import Displacement Map as Layer… (MUDBOX_PARITY §6 "Vector displacement
// round-trip: Mudbox's 'Displacement Map -> Sculpt Layer' import applies a scalar/vector
// map back to a level as a new layer"; ADR-031; docs/user/moving-from-another-program.md).
//
// The dialog (displacement_import_dialog.h) for the current object, then a background job
// with progress and Cancel (background_job.h): the map's tiles are read within a memory
// budget (io/image/image_tiles.h), and the layer's offsets computed under the viewport's
// mesh lock (bake::displacementLayer, which only reads the mesh). Back on the UI thread
// the layer is added by one undoable command run like every layer command
// (LevelController::runLayerCommand: on the level worker, then on the history, so Edit >
// Undo removes it), and becomes the current layer.
//
// An import started from the dialog that fails opens the dialog again with the reason in
// it, the path and settings kept; the dialog is deleted once an import succeeds or on Cancel.
//
// Refused, with a status message saying why: while another job, stroke or level command
// runs; an object without levels above the base (layers live there) or without UVs (the
// map is placed by them); a level waiting to be updated after an edit below it. The
// action is registered with the hotkey system without a default key (MUDBOX_PARITY §8
// lists none), so a key can be given in Preferences.

#include "app/displacement_import_dialog.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QMenu;
class QWidget;

namespace cumadh::app {

class BackgroundJob;
class HotkeyManager;
class LayerController;
class LevelController;
class VulkanViewport;

class DisplacementImportController final : public QObject {
    Q_OBJECT

  public:
    // Adds the command to `meshMenu` and registers it with `hotkeys`. `refusal` says why a
    // job that reads the scene may not start now (another file job runs), or is empty.
    DisplacementImportController(QWidget* window, VulkanViewport* viewport, LevelController* levels,
                                 LayerController* layers, QMenu* meshMenu, HotkeyManager* hotkeys,
                                 std::function<QString()> refusal);
    ~DisplacementImportController() override;

    // Stops a running job and waits for it. The main window calls it with the other jobs'
    // when it closes; also done when the application is about to quit and on destruction.
    void shutDown();

    // Opens the dialog for the current object (window-modal, not blocking); Import runs it.
    void showDialog();
    // Runs one import; finished() reports it.
    void run(const DisplacementImportRequest& request);

    bool busy() const { return m_job != nullptr || m_running; }

  signals:
    void message(const QString& text);
    void finished(bool ok, const QString& message);

  private:
    // Why `object` cannot take a layer from a map now, or empty.
    QString refusalFor(std::size_t object, const bake::DisplacementLayerSettings* settings) const;
    void report(bool ok, const QString& text);

    QWidget* m_window;
    VulkanViewport* m_viewport;
    LevelController* m_levels;
    LayerController* m_layers;
    std::function<QString()> m_refusal;
    QPointer<BackgroundJob> m_job;
    QPointer<DisplacementImportDialog> m_dialog; // open, or hidden while its import runs
    bool m_running = false;                      // from the job's start until the layer command has finished
};

} // namespace cumadh::app
