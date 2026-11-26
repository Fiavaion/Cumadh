#pragma once

// The first-run tutorial (PRD M6 "first-run tutorial scene"; ADR-030): on Cumadh's first launch,
// or from Help > Start Tutorial, it opens the tutorial scene (assets/tutorial/tutorial_head.obj,
// written by tools/gen_tutorial_scene.py) and shows the Tutorial panel (TutorialDock), whose
// steps a Mudbox user recognises: navigate, choose and size the Sculpt brush, sculpt with
// mirror, add and step levels, sculpt on a layer, freeze, paint, save.
//
// Each step is detected from the app's real state (tutorial_steps.h): this controller listens
// to the viewport, the level, stroke, symmetry, layer, paint and project controllers, keeps the
// counters a State needs, and judges the current step whenever the app is idle (no stroke, level
// command, undo or job in flight: the scene is only read then, on the UI thread, ADR-011).
//
// First run: a flag in preferences.ini (tutorial/firstRunDone), so it lives with the other
// preferences and scripted runs (Qt's test locations) never touch the user's. It is set when the
// tutorial starts on first run; Help > Start Tutorial starts it again at any time. The tutorial
// writes nothing else: the user saves the project wherever they choose.

#include "app/help/tutorial_steps.h"
#include "core/scene/camera.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>

#include <cstddef>
#include <cstdint>

class QEvent;

namespace cumadh::app {

class MainWindow;
class TutorialDock;

class TutorialController final : public QObject {
    Q_OBJECT

  public:
    // Creates the Tutorial panel (hidden until the tutorial starts) in `window`.
    explicit TutorialController(MainWindow* window);

    // On the first launch (the flag is not set): sets the flag and start()s. True if it started.
    bool startIfFirstRun();
    // Help > Start Tutorial: a tutorial in progress whose panel was closed is shown again where
    // it was; otherwise startOver().
    void start();
    // The panel's Restart: after offering to save unsaved changes, restart().
    void startOver();
    // Opens the tutorial scene and begins at the first step, without asking.
    void restart();

    // The panel's Back and Skip.
    void back();
    void skip();

    bool active() const { return m_active; }
    const tutorial::Progress& progress() const { return m_progress; }
    TutorialDock* dock() const { return m_dock; }
    // Why the last start could not open the scene (empty if it could).
    const QString& sceneError() const { return m_sceneError; }

    // assets/tutorial/tutorial_head.obj in the assets folder of this layout.
    static QString scenePath();
    // The preferences key of the first-run flag.
    static QString firstRunKey();

    // The app's state now, as the steps see it. Call only while the app is idle (see above).
    tutorial::State snapshot();

  signals:
    // The step, a step's status or the scene message changed.
    void progressChanged();
    // Step `index` was completed by the user's action.
    void stepCompleted(std::size_t index);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    bool idle() const;
    void scheduleEvaluate();
    void evaluate();
    void onCameraChanged();
    void resetCounters();

    MainWindow* m_window;
    TutorialDock* m_dock = nullptr;
    tutorial::Progress m_progress;
    bool m_active = false;
    bool m_evaluatePending = false;
    QString m_sceneError;

    // Counters behind tutorial::State, and what they are counted from.
    tutorial::State m_counts;
    Camera m_lastCamera;
    bool m_buttonHeld = false; // a mouse button is down in the viewport
    QElapsedTimer m_clock;
    qint64 m_lastWheelMs = -1;  // m_clock time of the last wheel event in the viewport
    uint64_t m_strokeTotal = 0; // StrokeController::totals().strokes last seen
    std::size_t m_lastLevelCount = 0;
    std::size_t m_lastShownLevel = 0;
};

} // namespace cumadh::app
