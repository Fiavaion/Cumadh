#pragma once

// The command-line options for profiles, autosave and crash recovery (ADR-028), kept out of
// main.cpp: --profile, --crash-test, --recover-test, --smoke-autosave and
// --smoke-autosave-recover. Every one but --profile needs --profile, so no test can touch
// the user's own data or preferences.

#include <QCommandLineOption>
#include <QCommandLineParser>

namespace cumadh::app {

struct RecoveryOptions {
    RecoveryOptions();
    void addTo(QCommandLineParser& parser) const;

    // Whether a test mode is set without --profile; `parser` has processed the arguments.
    bool missingProfile(const QCommandLineParser& parser) const;
    // A scripted run of the application (a smoke test, so Qt's test locations apply).
    bool smoke(const QCommandLineParser& parser) const;

    QCommandLineOption profile;
    QCommandLineOption crashTest;
    QCommandLineOption crashKind;
    QCommandLineOption recoverTest;
    QCommandLineOption smokeAutosave;
    QCommandLineOption smokeAutosaveRecover;
};

} // namespace cumadh::app
