#pragma once

// `cumadh --smoke-autosave` and `cumadh --smoke-autosave-recover`: autosave and crash recovery in
// the real application (PRD M6 "Autosave + crash recovery"; ADR-028). Both need --profile
// (a scratch data and configuration folder); ctest's cumadh_smoke_autosave runs them in turn
// (tests/app/autosave_smoke.cmake).
//
// Crash (first run), on the generated recovery scene (recovery_checks.h):
//   0. every folder and file kept for the user (configuration, hotkeys, brush presets, user
//      stamps and stencils) is in the profile (review F3);
//   1. the viewport draws; with no change, no autosave is taken over several intervals;
//   2. a Sculpt stroke through the mouse path; an autosave follows (the interval is
//      shortened to 200 ms), into the session's folder in the profile; the project is still
//      modified, the history still away from its clean marker, the status bar says so;
//   3. three more strokes, each autosaved: the scene's folder keeps the last three;
//   4. a fifth stroke, autosaved at once; the write is waited for without processing events,
//      autosave is shut down, then events are processed: the queued finish must do nothing
//      (review B1);
//   5. the scene's bytes go to <profile>/expected.bin, then the process crashes on purpose.
// Recover (second run):
//   6. the recovery prompt is up, keyboard-operable (every control a Tab stop with a name,
//      no mnemonic clash), listing the one copy;
//   7. Recover opens it as "sphere (recovered)": no file, modified, every level bit for bit
//      what the first run had (expected.bin);
//   8. the copy stays on disk until the clean exit (the ctest script checks it is gone, and
//      the marker with it).
// Exit code 0 means pass.

#include "app/smoke_test.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <vector>

namespace cumadh::app {

class MainWindow;

class AutosaveSmokeTest final : public QObject {
    Q_OBJECT

  public:
    enum class Mode { Crash, Recover };
    AutosaveSmokeTest(MainWindow* window, Mode mode);
    void start();

  private:
    struct Step {
        QString name;
        std::function<void()> act;
        std::function<QString()> check; // empty: done; "wait": not yet; else the failure
    };
    void buildCrashSteps();
    void buildRecoverSteps();
    void stroke(int index);
    void tick();
    void finish(SmokeResult result, const QString& message);

    MainWindow* m_window;
    Mode m_mode;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    bool m_acted = false;
    int m_ticks = 0;
    QTimer m_timer;
    int m_timestamp = 1000;
    int m_autosaves = 0;             // autosaves written
    int m_failures = 0;              // autosaves that failed
    int m_strokes = 0;               // strokes drawn
    int m_opened = -1;               // -1 none, 0 failed, 1 ok
    std::size_t m_historyBefore = 0; // the history's length before step 4's stroke
    QString m_lastMessage;
    QString m_folder;        // the copy's folder (Recover)
    qint64 m_quietUntil = 0; // step 1's end
};

} // namespace cumadh::app
