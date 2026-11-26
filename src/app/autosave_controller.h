#pragma once

// Autosave (PRD M6 "Autosave + crash recovery"; ADR-028; a Cumadh extension: Mudbox has no
// autosave, MUDBOX_PARITY specifies none).
//
// A timer at the preference's interval (Preferences > General, app_preferences.h). A tick
// autosaves only when the scene has changed since the last autosave (an edit, a material,
// the lights or an object's visibility), differs from its file (ProjectController::
// isModified) and has an object. While a stroke, command or job is in flight (the window's
// refusal, MainWindow::sceneChangeRefused) or the last autosave is still being written, it
// tries again in 15 s.
//
// The copy (io::snapshotProject) is taken here, on the UI thread, so no stroke or command can
// start meanwhile, holding the viewport's mesh lock (tried for 100 ms) only while it copies;
// the write (io::writeProjectSnapshot, Save's own entry writer, via a temporary file and a
// rename) runs on its own thread. The file goes to the session's folder for the scene
// (recovery.h), which keeps its last three; never the scene's own .cumadh. Undo, the clean
// marker and the modified mark are untouched. A manual save, or the scene being replaced
// (New, Open, Import, Recover), makes the scene's autosaves obsolete and they are deleted.
// The status bar says what happened (message()); nothing is modal.

#include "app/preferences/app_preferences.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

class QThread;

namespace cumadh::app {

class LevelController;
class LightingController;
class MaterialController;
class ProjectController;
class RecoverySession;
class VulkanViewport;

class AutosaveController final : public QObject {
    Q_OBJECT

  public:
    static constexpr int kKeepPerScene = 3;
    static constexpr int kRetryMs = 15'000;
    static constexpr int kLockWaitMs = 100;

    // `session` (not owned, may be null: no autosave) holds the folders; `refusal` says why
    // the scene is busy (empty: it is not).
    AutosaveController(QObject* parent, VulkanViewport* viewport, ProjectController* project,
                       LevelController* levels, MaterialController* materials, LightingController* lighting,
                       RecoverySession* session, std::function<QString()> refusal);
    ~AutosaveController() override;

    void setPreferences(const AutosavePreferences& preferences);
    // Scripted runs: a short interval in milliseconds (0: back to the preference's).
    void setIntervalForTesting(int milliseconds);

    // Takes an autosave now if one is due (see above). False, with why, if none started.
    bool autosaveNow(QString* why = nullptr);
    // Scripted runs: blocks until the write in flight, if any, has ended, without processing
    // events (so its finish is still queued).
    void waitForWriteForTesting();

    bool writing() const { return m_thread != nullptr; }
    // The last autosave written, and how long its copy held the mesh lock and its write took.
    QString lastFile() const { return m_lastFile; }
    double lastLockMs() const { return m_lastLockMs; }
    double lastWriteMs() const { return m_lastWriteMs; }

    // Waits for a write in flight (the window's shutdown); nothing starts afterwards.
    void shutDown();

  signals:
    void message(const QString& text);
    void finished(bool ok, const QString& file); // an autosave was written, or failed

  private:
    enum class Outcome {
        Started,
        NothingToDo, // off, unchanged, or no scene
        Busy,        // a stroke, command, job or write is in flight: try again soon
        Skipped,     // not enough memory: said in the status bar, tried at the next tick
    };
    Outcome attempt(QString* why);
    void changed() { m_changed = true; }
    void tick();
    void applyInterval();
    void sceneReplaced();
    // Deletes the current scene's autosaves (after the write in flight, if any).
    void dropSceneAutosaves();
    void writeFinished();

    VulkanViewport* m_viewport;
    ProjectController* m_project;
    RecoverySession* m_session;
    std::function<QString()> m_refusal;

    AutosavePreferences m_preferences;
    int m_testIntervalMs = 0;
    QTimer m_timer;
    QTimer m_retry;
    bool m_changed = false;
    bool m_stopped = false;
    QString m_folder;             // the current scene's autosave folder, once written
    QString m_folderKey;          // its sceneKey (the folder may have a number added)
    QStringList m_pendingRemoval; // folders to delete once the write in flight is done

    // The write in flight.
    QThread* m_thread = nullptr;
    uint64_t m_writeGeneration = 0; // the write in flight's number; shutDown() moves it on
    std::shared_ptr<std::atomic<bool>> m_cancel = std::make_shared<std::atomic<bool>>(false);
    struct Write;
    std::shared_ptr<Write> m_write;
    QString m_lastFile;
    double m_lastLockMs = 0.0;
    double m_lastWriteMs = 0.0;
};

} // namespace cumadh::app
