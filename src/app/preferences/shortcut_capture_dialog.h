#pragma once

// A small modal prompt that records the next key chord the user presses, for
// remapping a hotkey. It has no focusable controls, so every key (Tab and Space
// included) is captured and nothing can be pressed by accident; Esc cancels, which
// keeps it free of keyboard traps (.claude/rules/accessibility.md).
//
// QKeySequenceEdit is not used because it swallows Tab while focused, trapping keyboard
// users inside the hotkey table.

#include <QDialog>
#include <QKeySequence>

#include <optional>

namespace cre::app {

class ShortcutCaptureDialog final : public QDialog {
    Q_OBJECT

  public:
    // Shows the prompt for `commandName`. Returns the chord pressed, or nothing if the
    // user cancelled with Esc or closed the window.
    static std::optional<QKeySequence> capture(QWidget* parent, const QString& commandName);

  protected:
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

  private:
    ShortcutCaptureDialog(QWidget* parent, const QString& commandName);

    QKeySequence m_result;
};

} // namespace cre::app
