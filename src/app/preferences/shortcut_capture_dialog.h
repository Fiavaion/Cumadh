#pragma once

// A small modal prompt that records the next key chord the user presses, for
// remapping a hotkey. It has no focusable controls, so every key (Space included) is
// captured and nothing can be pressed by accident; Esc cancels. Tab and Shift+Tab are
// refused with a visible message: bound as hotkeys they would stop keyboard users
// moving between controls, a keyboard trap (.claude/rules/accessibility.md).
//
// QKeySequenceEdit is not used because it swallows Tab while focused, trapping keyboard
// users inside the hotkey table.

#include <QDialog>
#include <QKeySequence>

#include <optional>

class QLabel;

namespace cumadh::app {

class ShortcutCaptureDialog final : public QDialog {
    Q_OBJECT

  public:
    // Shows the prompt for `commandName`. Returns the chord pressed, or nothing if the
    // user cancelled with Esc or closed the window.
    static std::optional<QKeySequence> capture(QWidget* parent, const QString& commandName);

    ShortcutCaptureDialog(QWidget* parent, const QString& commandName);

    // The chord recorded so far (empty until one is accepted), and whether the
    // "Tab cannot be a shortcut" message is showing. For the UI smoke checks.
    const QKeySequence& recorded() const { return m_result; }
    bool tabRefusalShown() const;

  protected:
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

  private:
    QKeySequence m_result;
    QLabel* m_refusal = nullptr;
};

} // namespace cumadh::app
