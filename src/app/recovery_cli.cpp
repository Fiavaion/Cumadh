#include "app/recovery_cli.h"

#include <QApplication>

namespace cumadh::app {

RecoveryOptions::RecoveryOptions()
    : profile(QStringLiteral("profile"),
              QApplication::translate("main",
                                      "Keep preferences, logs, autosaves and crash files in <dir> instead of "
                                      "the user's own folders (tests, trying things out)."),
              QStringLiteral("dir")),
      crashTest(QStringLiteral("crash-test"),
                QApplication::translate("main",
                                        "With --profile: autosave a generated scene, then crash on purpose, "
                                        "leaving a crash file and the session marker (tests).")),
      crashKind(QStringLiteral("crash-kind"),
                QApplication::translate("main",
                                        "With --crash-test: how to crash: access (the default), abort, "
                                        "invalid-parameter or worker-overflow (tests)."),
                QStringLiteral("kind"), QStringLiteral("access")),
      recoverTest(QStringLiteral("recover-test"),
                  QApplication::translate("main",
                                          "With --profile: find the autosave a crashed session left, open "
                                          "it without a window and compare it with the scene "
                                          "--crash-test autosaved, then exit. Exit code 0 means pass.")),
      smokeAutosave(QStringLiteral("smoke-autosave"),
                    QApplication::translate(
                        "main", "With --profile: sculpt, check the autosaves, then crash on purpose "
                                "(the first half of the autosave smoke test).")),
      smokeAutosaveRecover(
          QStringLiteral("smoke-autosave-recover"),
          QApplication::translate("main",
                                  "With --profile, after --smoke-autosave: recover the autosave from the "
                                  "prompt and compare it bit for bit, then exit. Exit code 0 means pass.")) {}

void RecoveryOptions::addTo(QCommandLineParser& parser) const {
    parser.addOption(profile);
    parser.addOption(crashTest);
    parser.addOption(crashKind);
    parser.addOption(recoverTest);
    parser.addOption(smokeAutosave);
    parser.addOption(smokeAutosaveRecover);
}

bool RecoveryOptions::missingProfile(const QCommandLineParser& parser) const {
    const bool test = parser.isSet(crashTest) || parser.isSet(recoverTest) || parser.isSet(smokeAutosave) ||
                      parser.isSet(smokeAutosaveRecover);
    return test && !parser.isSet(profile);
}

bool RecoveryOptions::smoke(const QCommandLineParser& parser) const {
    return parser.isSet(smokeAutosave) || parser.isSet(smokeAutosaveRecover);
}

} // namespace cumadh::app
