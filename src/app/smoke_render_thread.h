#pragma once

// `cumadh --smoke-render-thread`: the render thread's lifecycle under stress (ADR-006).
//
// Drives the real viewport through what its users and the window system do to it and
// checks the viewport's promises after each:
//   - re-import and visibility storms with resizes: every setScene() succeeds and
//     frames keep coming;
//   - a failed upload: setScene() returns false, and the Objects panel, framing and
//     picking see no scene (nothing undrawn is left behind);
//   - a render thread stopped right after it reported "started": that stale report
//     must not mark the viewport as running;
//   - closing during a start-up upload of many objects: the stop lands between
//     objects instead of after all of them;
//   - bounded waits, on a second RenderThread of its own: call() gives up on a job the
//     busy thread has not started, and stop() detaches a thread that does not finish.
// It fails on any Vulkan validation error. Exit code 0 (SmokeResult::Pass) means pass.

#include <QObject>
#include <QString>
#include <QStringList>

namespace cumadh::app {

class MainWindow;

class RenderThreadSmokeTest final : public QObject {
    Q_OBJECT

  public:
    explicit RenderThreadSmokeTest(MainWindow* window) : m_window(window) {}

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    void run();
    void checkStorms();
    void checkFailedUpload();
    void checkStaleStatus();
    void checkCloseDuringUpload();
    void checkBoundedWaits();
    // Pumps events until `frames` more frames are presented or `timeoutMs` passes.
    bool waitFrames(int frames, int timeoutMs);
    // Pumps events until the viewport is exposed (its render thread has been started).
    bool waitExposed(int timeoutMs);
    void check(bool ok, const QString& what);

    MainWindow* m_window;
    QStringList m_failures;
    QStringList m_notes;
};

} // namespace cumadh::app
