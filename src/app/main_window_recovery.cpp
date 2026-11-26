// MainWindow's autosave and crash recovery (PRD M6 "Autosave + crash recovery"; ADR-028;
// a Cumadh extension: Mudbox has no autosave or recovery, MUDBOX_PARITY specifies none).

#include "app/autosave_controller.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/project_controller.h"
#include "app/recovery.h"
#include "app/recovery_dialog.h"
#include "app/viewport/vulkan_viewport.h"

#include <QStatusBar>
#include <QTimer>

#include <memory>

namespace cumadh::app {

RecoveryDialog* MainWindow::recoveryDialog() const { return m_recoveryDialog; }

void MainWindow::startSession(RecoverySession* session) {
    m_session = session;
    m_autosave = new AutosaveController(this, m_viewport, m_project, m_levels, m_materials, m_lighting,
                                        session, [this] { return sceneChangeRefused(); });
    connect(m_autosave, &AutosaveController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 15'000); });
    m_autosave->setPreferences(loadAutosavePreferences());
    if (session != nullptr && !session->markerFailure().isEmpty()) {
        // Without its marker the session takes no autosaves (recovery.h): said once, not
        // left silent (review F4).
        //: %1 a folder
        statusBar()->showMessage(tr("Autosave is off: Cumadh could not create its session file in %1.")
                                     .arg(session->markerFailure()),
                                 60'000);
    }
    // Once the window is shown and the event loop runs, so the prompt comes up over it.
    QTimer::singleShot(0, this, &MainWindow::offerRecovery);
}

bool MainWindow::applyAutosavePreferences(const AutosavePreferences& preferences) {
    const bool saved = saveAutosavePreferences(preferences);
    if (m_autosave != nullptr) {
        m_autosave->setPreferences(preferences);
    }
    return saved;
}

bool MainWindow::recoveryPending() const {
    return m_session != nullptr && m_session->active() && !m_session->findOrphans().empty();
}

void MainWindow::offerRecovery() {
    if (m_session == nullptr || !m_session->active()) {
        return;
    }
    std::vector<RecoveryCandidate> candidates = m_session->findOrphans();
    if (candidates.empty()) {
        return;
    }
    auto* dialog = new RecoveryDialog(std::move(candidates), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    m_recoveryDialog = dialog;
    connect(dialog, &RecoveryDialog::chosen, this, [this, dialog](RecoveryDialog::Choice choice) {
        switch (choice) {
        case RecoveryDialog::Choice::Recover: {
            const RecoveryCandidate candidate = dialog->selected();
            // Unsaved changes made meanwhile are asked about first, as for Open.
            if (m_project->maybeSave([this, candidate] { recover(candidate); })) {
                recover(candidate);
            }
            break;
        }
        case RecoveryDialog::Choice::Later:
            statusBar()->showMessage(
                tr("The autosaved copies are kept; Cumadh offers them again when it next "
                   "starts."),
                15'000);
            break;
        }
    });
    // Discard: the one copy the user confirmed (the dialog asked).
    connect(dialog, &RecoveryDialog::discarded, this, [this](const RecoveryCandidate& candidate) {
        m_session->discard(candidate);
        //: %1 the scene's name
        statusBar()->showMessage(tr("The autosaved copy of %1 was deleted.").arg(candidate.name), 15'000);
    });
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void MainWindow::recover(const RecoveryCandidate& candidate) {
    // The copy is this session's to delete only once it is open (a crash meanwhile, or a
    // copy that cannot be read, leaves it to be offered again).
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection =
        connect(m_project, &ProjectController::opened, this, [this, connection, candidate](bool ok) {
            disconnect(*connection);
            if (ok && m_session != nullptr) {
                m_session->adopt(candidate);
            }
        });
    m_project->openRecovered(candidate.files, candidate.name);
}

} // namespace cumadh::app
