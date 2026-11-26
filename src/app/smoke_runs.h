#pragma once

// Starting the scripted run the command line asked for (smoke_cli.h) on the shown main
// window, kept out of main.cpp (TD-044). Each smoke test, benchmark or golden check is a
// QObject that drives the window from timers and ends the event loop with its exit code.

#include <QObject>

#include <memory>

class QCommandLineParser;

namespace cumadh::app {

class MainWindow;
struct RecoveryOptions;
struct ScriptedRun;
struct SmokeOptions;

// Starts `run` on `window` (shown, its file imported or opened): the object that drives it,
// which must live until the event loop ends; null when the run is not a scripted one.
std::unique_ptr<QObject> startScriptedRun(MainWindow* window, const ScriptedRun& run,
                                          const SmokeOptions& options, const RecoveryOptions& recovery,
                                          const QCommandLineParser& parser);

} // namespace cumadh::app
