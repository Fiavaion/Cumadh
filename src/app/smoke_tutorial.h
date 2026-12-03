#pragma once

// `cumadh --smoke-tutorial [--smoke-output <dir>]`: the first-run tutorial and the in-app help end
// to end (PRD M6 "User docs, first-run tutorial scene"; ADR-030; app/help/).
//
//   1. First run: with the flag cleared (Qt's test locations, never the user's preferences),
//      startIfFirstRun() opens the tutorial scene and the Tutorial panel and sets the flag; a
//      second call does nothing.
//   2. The panel: accessible names, buttons that Tab reaches but a click does not focus, and the
//      window's keyboard checks (smoke_ui_checks.h) with the panel shown; then, the tutorial
//      restarted, Skip Step and Back through the real buttons.
//   3. Each step done the way a user does it, through the hotkeys' actions, the panels' widgets
//      and synthetic mouse input (qt_handleMouseEvent, the platform input path): Alt+left,
//      middle and right drags; the Sculpt brush, B and M then a drag; X and a stroke; Shift+D
//      and Page Down; Page Up, New Layer, a stroke and the Opacity box; the Freeze brush and a
//      stroke; Paint Mode, the Diffuse channel set up, a stroke; Save. After each, the panel
//      must be on the next step, having said the last one was done.
//   4. The panel ends at its last page; Help > User Guide shows index.md and every page it
//      links to is found and has text; Help > Hotkeys shows hotkeys.md.
//   5. File > New From Starter: each starter (assets/starters) opens from its menu item as one
//      unmodified object named as the item (fix request C-003).
//   6. The window closes without asking.
// With --smoke-output, the panel after each step and the guide window are saved as PNGs and the
// project as tutorial.cumadh there; otherwise the project goes to a temporary folder.
// Exit code 0 (SmokeResult::Pass) means pass.

#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <cstddef>

class QWidget;

namespace cumadh::app {

class MainWindow;

class TutorialSmokeTest final : public QObject {
    Q_OBJECT

  public:
    TutorialSmokeTest(MainWindow* window, QString outputDirectory);

    // Starts the run. Ends the process with a SmokeResult (see above).
    void start();

  private:
    void run();
    bool firstRun();
    bool firstRunLayout();
    bool panelChecks();
    bool steps();
    bool help();
    bool starters();
    // Triggers the action with object name `id` (as its hotkey or menu item does).
    bool trigger(const QString& id);
    void drag(Qt::MouseButton button, Qt::KeyboardModifiers modifiers, QPointF from, QPointF to);
    // A left-button stroke across the middle of the viewport, `row` pixels below its centre.
    void stroke(double row);
    QPointF centre() const;
    bool waitFrames(int frames, int timeoutMs);
    bool waitIdle(int timeoutMs);
    // Waits until the tutorial is on step `index` (or finished, for the step count).
    bool waitForStep(std::size_t index, const QString& what);
    void savePicture(QWidget* widget, const QString& name);
    void check(bool ok, const QString& what);
    void finish();

    MainWindow* m_window;
    QString m_outputDirectory;
    QTemporaryDir m_temporary; // the project's folder without --smoke-output (removed at exit)
    int m_timestamp = 0;
    int m_saved = -1; // -1 none yet, 0 failed, 1 ok
    QStringList m_failures;
    QStringList m_notes;
};

} // namespace cumadh::app
