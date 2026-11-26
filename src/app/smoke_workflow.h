#pragma once

// `cumadh --smoke-workflow <mesh> --smoke-output <dir>` and
// `cumadh --smoke-workflow-reopen <dir>/workflow.cumadh`: the student's whole path in two
// processes (PRD M6 must "Fresh Windows 11 lab image: silent install, launch, sculpt,
// save, reopen - scripted smoke test"; the Success Metric in CLAUDE.md; MUDBOX_PARITY §1
// File menu, §12 OBJ import, §7 and §8 Shift+D, §3 the Sculpt brush; ADR-020, ADR-027).
//
//   --smoke-workflow (process 1)
//     1. main() imports <mesh> through MainWindow::importMeshFile, as `cumadh mesh.obj` does;
//     2. Mesh > Add New Subdivision Level (the Shift+D action) twice, through the level
//        controller's job;
//     3. three Sculpt strokes from synthetic mouse input (qt_handleMouseEvent, the pen
//        path's entry point) through the stroke worker: each goes on the history and the
//        shown level's positions change;
//     4. Save to <dir>/workflow.cumadh through ProjectController (its background job, under
//        the mesh lock): not modified afterwards, the file is the project's path;
//     5. writes <dir>/workflow.cumadh.fingerprint: every level's vertex and face counts and a
//        64-bit FNV-1a hash of its positions' and detail's bits, and the active level;
//     6. closes the main window, the user's quit (closeEvent asks nothing: it is saved),
//        so the process ends the way a student's does.
//   --smoke-workflow-reopen (process 2)
//     the .cumadh is the positional argument, so main() opens it on the command-line path
//     Explorer's open verb uses (packaging/windows); the opened scene's fingerprint must
//     equal the saved one line for line, unmodified and with an empty history; then the
//     window is closed as above.
// Two processes: the file has to survive a real quit, not just an in-process reopen
// (cumadh --smoke-project covers that, with paint, materials and lights).
// Exit code 0 (SmokeResult::Pass) means pass.

#include <QObject>
#include <QString>
#include <QStringList>

namespace cumadh {
class MultiresMesh;
}

namespace cumadh::app {

class MainWindow;

class WorkflowSmokeTest final : public QObject {
    Q_OBJECT

  public:
    enum class Mode { Sculpt, Reopen };

    // Sculpt: `path` is the folder the project is saved in. Reopen: the .cumadh main() is
    // opening.
    WorkflowSmokeTest(MainWindow* window, Mode mode, QString path);

    // Starts the run. Ends the process with a SmokeResult (see above).
    void start();

    // The file name the sculpt run saves in its folder.
    static QString projectFileName();

  private:
    void run();
    bool sculpt();
    bool reopen();
    // Press, drag and release across the object, offset vertically by `row` pixels.
    void stroke(double row);
    bool waitFrames(int frames, int timeoutMs);
    bool waitIdle(int timeoutMs);
    void check(bool ok, const QString& what);
    void finish();

    MainWindow* m_window;
    Mode m_mode;
    QString m_path;
    int m_timestamp = 0;
    int m_saved = -1; // -1 none yet, 0 failed, 1 ok
    int m_opened = -1;
    QString m_lastMessage;
    QStringList m_failures;
    QStringList m_notes;
};

// Every level's counts and the hash of its positions' and detail's bits, one line each,
// then the active level: equal fingerprints mean bit-identical geometry (for this test).
QStringList meshFingerprint(const MultiresMesh& mesh);

} // namespace cumadh::app
