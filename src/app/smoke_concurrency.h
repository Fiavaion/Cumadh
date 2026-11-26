#pragma once

// `cumadh --smoke-concurrency <mesh>` and `cumadh --smoke-quit-mid-stroke`: the one-writer rule
// and the shutdown order of the threads that write the scene (ARCHITECTURE §7, ADR-011;
// the M2 review's B1, B2, F1 and F12).
//
// A helper thread holds the viewport's mesh lock to make a worker fall behind at a
// chosen moment, as a slow dab on a dense level or a long undo would, but
// deterministically. Then, in the real window:
//   --smoke-concurrency
//     1. a stroke in flight: undo, adding a level and Import are refused, and the
//        Import command is disabled; the stroke's undo entry arrives once it is done;
//     2. an undo job in flight: Import (the scene change that clears the history the job
//        is using), a stroke and adding a level are refused; the undo completes and
//        restores the level bit for bit; Import works once it is idle;
//     3. sculpt layers (ADR-013): a layer command is refused while a stroke is in
//        flight, and while a layer command runs a stroke, adding a level and Import are
//        refused; the held-back command then applies and goes on the history;
//     4. a render thread restarted while the lock is held waits for it before it
//        uploads the shown meshes (no frame is presented until the lock is released).
//   --smoke-quit-mid-stroke
//     a stroke is released and the event loop ends at once while the worker is still
//     behind; the process must exit in bounded time, and when the viewport (which owns
//     the scene) is destroyed no stroke may still be in flight. ctest runs it five
//     times, each with a timeout. A failure there ends the process with
//     SmokeResult::BrokenPromise at once, since the exit code is already decided.
// Exit code 0 (SmokeResult::Pass) means pass.

#include <QObject>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <memory>

namespace cumadh::app {

class MainWindow;
class MeshLockHolder;

class ConcurrencySmokeTest final : public QObject {
    Q_OBJECT

  public:
    enum class Mode { Concurrency, QuitMidStroke };

    // `meshPath`: a mesh Import may read (Concurrency only).
    ConcurrencySmokeTest(MainWindow* window, Mode mode, QString meshPath);
    ~ConcurrencySmokeTest() override;

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    void run();
    bool load();
    void checkRefusedDuringStroke();
    void checkRefusedDuringUndo();
    void checkLayerCommands();
    void checkCommandsRefusedDuringJob(uint32_t id);
    void checkRenderRestartWaits();
    void quitMidStroke();
    // Press, drag and release across the object in the viewport's centre.
    void stroke();
    bool waitFrames(int frames, int timeoutMs);
    bool waitIdle(int timeoutMs);
    void check(bool ok, const QString& what);
    void finish();

    MainWindow* m_window;
    Mode m_mode;
    QString m_meshPath;
    int m_timestamp = 0;
    std::unique_ptr<MeshLockHolder> m_holder;
    QStringList m_failures;
    QStringList m_notes;
};

} // namespace cumadh::app
