#pragma once

// The command-line options for scripted runs, kept out of main.cpp (TD-044): the smoke tests,
// benchmarks and golden-image checks, the paint path overrides they use, and writing the
// hotkey cheat sheet. The profile, autosave and crash-recovery options are recovery_cli.h's;
// starting the run on the window is smoke_runs.h's.
//
// main.cpp registers both option sets, processes the arguments, then reads a ScriptedRun:
// which run was asked for, its benchmark settings (checked here, a usage error exits 2) and
// the file it imports or opens.

#include "app/bench_layers.h"
#include "app/bench_paint.h"
#include "app/bench_render.h"
#include "app/bench_stroke.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QString>

#include <optional>

namespace cumadh::app {

struct RecoveryOptions;

struct SmokeOptions {
    SmokeOptions();
    void addTo(QCommandLineParser& parser) const;

    QCommandLineOption smoke;
    QCommandLineOption smokeRender;
    QCommandLineOption smokeNav;
    QCommandLineOption smokeMultires;
    QCommandLineOption smokeDirtyUpload;
    QCommandLineOption smokeLayers;
    QCommandLineOption smokeFreeze;
    QCommandLineOption smokeRemesh;
    QCommandLineOption smokeGuides;
    QCommandLineOption smokeStamps;
    QCommandLineOption smokePbr;
    QCommandLineOption smokePaint;
    QCommandLineOption smokeUv;
    QCommandLineOption smokeGpuPaint;
    QCommandLineOption paintCpu;
    QCommandLineOption paintGpuBudget;
    QCommandLineOption presentMode;
    QCommandLineOption paceHz;
    QCommandLineOption smokeProject;
    QCommandLineOption smokeWorkflow;
    QCommandLineOption smokeWorkflowReopen;
    QCommandLineOption smokeTutorial;
    QCommandLineOption writeHotkeysDoc;
    QCommandLineOption benchShading;
    QCommandLineOption benchTextured;
    QCommandLineOption benchFilters;
    QCommandLineOption benchViewport;
    QCommandLineOption smokeOutput;
    QCommandLineOption smokeTablet;
    QCommandLineOption smokeRenderThread;
    QCommandLineOption benchRender;
    QCommandLineOption benchGenerate;
    QCommandLineOption smokeConcurrency;
    QCommandLineOption smokeQuitMidStroke;
    QCommandLineOption benchStroke;
    QCommandLineOption benchPaint;
    QCommandLineOption benchSide;
    QCommandLineOption benchPenSpeed;
    QCommandLineOption benchSpacing;
    QCommandLineOption benchStrokes;
    QCommandLineOption benchStamp;
    QCommandLineOption benchStencil;
    QCommandLineOption benchScreen;
    QCommandLineOption benchLayers;
    QCommandLineOption benchToggles;
    QCommandLineOption benchBand;
    QCommandLineOption goldenBrushes;
    QCommandLineOption goldenDir;
    QCommandLineOption goldenWrite;
    QCommandLineOption benchFrames;
};

// What the command line asks of a scripted run (each flag one option above).
struct ScriptedRun {
    bool smokeClear = false;
    bool smokeRender = false;
    bool smokeNav = false;
    bool smokeMultires = false;
    bool smokeTablet = false;
    bool smokeRenderThread = false;
    bool smokeDirtyUpload = false;
    bool smokeConcurrency = false;
    bool smokeQuitMidStroke = false;
    bool bench = false;
    bool benchStroke = false;
    bool benchPaint = false;
    bool smokeLayers = false;
    bool smokeFreeze = false;
    bool smokeRemesh = false;
    bool smokeGuides = false;
    bool smokeStamps = false;
    bool smokePbr = false;
    bool smokePaint = false;
    bool smokeGpuPaint = false;
    bool smokeProject = false;
    bool smokeUv = false;
    bool smokeWorkflow = false;
    bool smokeWorkflowReopen = false;
    bool benchLayers = false;
    bool goldenBrushes = false;
    bool smokeTutorial = false;
    bool writeHotkeysDoc = false;
    bool autosaveSmoke = false; // --smoke-autosave or --smoke-autosave-recover (recovery_cli.h)

    BenchOptions benchOptions;
    StrokeBenchOptions strokeOptions;
    PaintBenchOptions paintOptions;
    LayerBenchOptions layerOptions;

    // Any scripted run: Qt's test locations, no tablet preference, no session unless it is
    // the autosave smoke test.
    bool smoke = false;
    // The file to import or open before the run starts: the run's own mesh option, none for
    // the runs that make their own scene, else the command line's file argument.
    QString meshPath;
};

// Reads the run from `parser` (its arguments processed). A usage error is printed to stderr
// and gives no run: exit with code 2.
std::optional<ScriptedRun> readScriptedRun(const SmokeOptions& options, const RecoveryOptions& recovery,
                                           const QCommandLineParser& parser);

} // namespace cumadh::app
