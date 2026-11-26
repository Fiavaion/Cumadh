#pragma once

// The crash recovery prompt (PRD M6 "Autosave + crash recovery"; ADR-028; a Cumadh extension).
//
// Shown, not modal, once the window is up when the last session did not end cleanly and
// left autosaves: a list of the copies (scene name and time) and Recover (the default),
// Discard and Later (Escape, or closing the dialog). Discard deletes the selected copy only,
// after a confirmation whose default answer keeps it; the dialog stays open on the others and
// closes when none is left. Every control is a Tab stop with a name a screen reader reads; the
// list's items say the name and the time. The dialog only reports the choice (chosen(),
// discarded()); the window does the work.

#include "app/recovery.h"

#include <QDialog>

#include <functional>
#include <memory>
#include <vector>

class QListWidget;
class QMessageBox;
class QPushButton;

namespace cumadh::app {

class RecoveryDialog final : public QDialog {
    Q_OBJECT

  public:
    enum class Choice { Recover, Later };

    RecoveryDialog(std::vector<RecoveryCandidate> candidates, QWidget* parent);

    // The copies still listed (Discard removes one).
    const std::vector<RecoveryCandidate>& candidates() const { return m_candidates; }
    // The copy selected in the list (the newest at first).
    const RecoveryCandidate& selected() const;

    // Presses Recover or Later (scripted runs).
    void choose(Choice choice);
    // What Discard does: asks to confirm (confirmDiscard), then removes the selected copy from
    // the list and reports it (discarded()); closes the dialog once no copy is left.
    void discardSelected();
    // Replaces the confirmation question (tests): true deletes. By default it is the message
    // box of makeDiscardConfirmation(), run modally.
    void setConfirmation(std::function<bool(const RecoveryCandidate&)> confirm);

  signals:
    void chosen(cumadh::app::RecoveryDialog::Choice choice);
    void discarded(const cumadh::app::RecoveryCandidate& candidate);

  protected:
    void reject() override; // Escape and the close button mean Later

  private:
    int selectedRow() const;

    std::vector<RecoveryCandidate> m_candidates;
    QListWidget* m_list = nullptr;
    std::function<bool(const RecoveryCandidate&)> m_confirm;
    bool m_done = false;
};

// The question Discard asks: it names the copy (scene and time) and says it cannot be undone;
// Delete Copy and Cancel, with Cancel the default and the Escape answer.
std::unique_ptr<QMessageBox> makeDiscardConfirmation(const RecoveryCandidate& candidate, QWidget* parent);

} // namespace cumadh::app
