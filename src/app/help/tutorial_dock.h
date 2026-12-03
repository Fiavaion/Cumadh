#pragma once

// The Tutorial panel (ADR-030; tutorial_controller.h): a dockable, non-modal panel that lists
// the tutorial's steps with each one's state in words (not by colour alone), shows the current
// step's instructions, and has Back, Skip Step and Restart buttons, pinned above the scrolling
// text so a short panel never hides them (their widths never set the column's). A step completes by itself
// when the user does it in the viewport or the panels; the panel then says so and shows the
// next one.
//
// Keyboard: Tab reaches the instructions, the step list and the buttons. The buttons take the
// focus from Tab only, not from a click, so a key meant for the viewport (Space, a hotkey)
// never presses Skip by accident after the button was clicked.

#include <QDockWidget>
#include <QString>

#include <cstddef>

class QLabel;
class QListWidget;
class QPushButton;

namespace cumadh::app {

class TutorialController;

namespace tutorial {
enum class Step;
}

class TutorialDock final : public QDockWidget {
    Q_OBJECT

  public:
    TutorialDock(TutorialController* controller, QWidget* parent);

    // The step's short title and its instructions (translated).
    static QString stepTitle(tutorial::Step step);
    static QString stepInstructions(tutorial::Step step);

    // Shows the controller's progress. The panel never takes the keyboard focus by itself: the
    // steps' single-key hotkeys (B, M, X, P) must keep reaching the window.
    void refresh();

    QString heading() const;
    QString instructions() const;
    QString feedback() const;
    QListWidget* stepList() const { return m_steps; }
    QPushButton* backButton() const { return m_back; }
    QPushButton* skipButton() const { return m_skip; }
    QPushButton* restartButton() const { return m_restart; }
    QPushButton* guideButton() const { return m_guide; }

  signals:
    // "Open the User Guide" on the last page.
    void userGuideRequested();

  private:
    void onStepCompleted(std::size_t index);
    // The progress line under the buttons: shown only while it has something to say.
    void setFeedback(const QString& text);

    TutorialController* m_controller;
    QLabel* m_intro;
    QListWidget* m_steps;
    QLabel* m_heading;
    QLabel* m_instructions;
    QLabel* m_feedback;
    QPushButton* m_back;
    QPushButton* m_skip;
    QPushButton* m_restart;
    QPushButton* m_guide;
};

} // namespace cumadh::app
