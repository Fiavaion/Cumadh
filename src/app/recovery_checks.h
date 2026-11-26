#pragma once

// The headless crash and recovery checks (PRD M6 "Autosave + crash recovery", §5 Stability;
// ADR-028; TD-003), run by ctest's cumadh_crash_recovery in a scratch profile (--profile):
//
//   cumadh --crash-test    starts a session, autosaves a generated sculpted scene into it with
//                       the autosave's own code (copy, then write), and crashes on purpose
//                       (platform::crashForTest), leaving the session marker, the autosave
//                       and a crash file behind. Never exits normally.
//   cumadh --recover-test  starts a new session, finds the crashed one's orphaned autosave,
//                       opens it with the project reader, compares every level with the same
//                       generated scene bit for bit, adopts it and ends cleanly. Exit 0: pass.
//
// No window and no GPU: the crash handler, the session marker, the autosave folders and the
// reader are what is tested; cumadh --smoke-autosave tests the same in the running application.

#include <QByteArray>
#include <QString>

namespace cumadh {
struct Scene;
}

namespace cumadh::app {

class RecoverySession;

// The generated scene both checks use: a quad sphere at level 2 with sculpted detail, a
// sculpt layer and freeze masks, the same bits on every run.
Scene makeRecoveryTestScene();

// Every stored array of every level of every object (positions, detail, layers, masks), as
// raw bytes: two scenes are the same bit for bit when these are equal.
QByteArray sceneBytes(const Scene& scene);

// `kind`: --crash-kind's value; an unknown one fails the test (exit 2) before anything is written.
int runCrashTest(RecoverySession& session, const QString& kind);
int runRecoverTest(RecoverySession& session);

} // namespace cumadh::app
