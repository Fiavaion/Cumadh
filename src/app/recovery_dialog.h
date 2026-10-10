#pragma once

// The crash recovery prompt (PRD M6 "Autosave + crash recovery"; ADR-028; a Cré extension).
//
// Shown, not modal, once the window is up when the last session did not end cleanly and
// left autosaves newer than their files: a list of the copies (scene name and time) and
// Recover (the default), Discard and Later (Escape, or closing the dialog). Every control is
// a Tab stop with a name a screen reader reads; the list's items say the name and the time.
// The dialog only reports the choice (chosen()); the window does the work.

#include "app/recovery.h"

#include <QDialog>

#include <vector>

class QListWidget;
class QPushButton;

namespace cre::app {

class RecoveryDialog final : public QDialog {
    Q_OBJECT

  public:
    enum class Choice { Recover, Discard, Later };

    RecoveryDialog(std::vector<RecoveryCandidate> candidates, QWidget* parent);

    const std::vector<RecoveryCandidate>& candidates() const { return m_candidates; }
    // The copy selected in the list (the newest at first).
    const RecoveryCandidate& selected() const;

    // Presses a button (scripted runs).
    void choose(Choice choice);

  signals:
    void chosen(cre::app::RecoveryDialog::Choice choice);

  protected:
    void reject() override; // Escape and the close button mean Later

  private:
    std::vector<RecoveryCandidate> m_candidates;
    QListWidget* m_list = nullptr;
    bool m_done = false;
};

} // namespace cre::app
