#include "app/smoke_runs.h"

#include "app/bench_layers.h"
#include "app/bench_paint.h"
#include "app/bench_render.h"
#include "app/bench_stroke.h"
#include "app/golden_brushes.h"
#include "app/main_window.h"
#include "app/recovery_cli.h"
#include "app/smoke_autosave.h"
#include "app/smoke_cli.h"
#include "app/smoke_concurrency.h"
#include "app/smoke_dirty_upload.h"
#include "app/smoke_freeze.h"
#include "app/smoke_gpu_paint.h"
#include "app/smoke_guides.h"
#include "app/smoke_layers.h"
#include "app/smoke_multires.h"
#include "app/smoke_nav.h"
#include "app/smoke_paint.h"
#include "app/smoke_pbr.h"
#include "app/smoke_project.h"
#include "app/smoke_remesh.h"
#include "app/smoke_render_thread.h"
#include "app/smoke_stamps.h"
#include "app/smoke_tablet.h"
#include "app/smoke_test.h"
#include "app/smoke_tutorial.h"
#include "app/smoke_uv.h"
#include "app/smoke_workflow.h"

#include <QCommandLineParser>

namespace cumadh::app {

namespace {

template <typename Test>
std::unique_ptr<QObject> started(std::unique_ptr<Test> test) {
    test->start();
    return test;
}

} // namespace

std::unique_ptr<QObject> startScriptedRun(MainWindow* window, const ScriptedRun& run,
                                          const SmokeOptions& options, const RecoveryOptions& recovery,
                                          const QCommandLineParser& parser) {
    const QString output = parser.value(options.smokeOutput);
    const QString goldenDir = parser.value(options.goldenDir);
    const bool goldenWrite = parser.isSet(options.goldenWrite);
    if (run.autosaveSmoke) {
        return started(std::make_unique<AutosaveSmokeTest>(window, parser.isSet(recovery.smokeAutosave)
                                                                       ? AutosaveSmokeTest::Mode::Crash
                                                                       : AutosaveSmokeTest::Mode::Recover));
    }
    if (run.smokeTutorial) {
        return started(std::make_unique<TutorialSmokeTest>(window, output));
    }
    if (run.smokeWorkflow || run.smokeWorkflowReopen) {
        using Mode = WorkflowSmokeTest::Mode;
        return started(std::make_unique<WorkflowSmokeTest>(window,
                                                           run.smokeWorkflow ? Mode::Sculpt : Mode::Reopen,
                                                           run.smokeWorkflow ? output : run.meshPath));
    }
    if (run.smokeUv) {
        return started(std::make_unique<UvSmokeTest>(window, output));
    }
    if (run.benchPaint) {
        return started(std::make_unique<PaintBenchmark>(window, run.paintOptions));
    }
    if (run.smokeGpuPaint) {
        return started(std::make_unique<GpuPaintSmokeTest>(window));
    }
    if (run.smokePaint) {
        return started(std::make_unique<PaintSmokeTest>(window, output));
    }
    if (run.smokeProject) {
        return started(std::make_unique<ProjectSmokeTest>(window, output));
    }
    if (run.smokePbr) {
        return started(std::make_unique<PbrSmokeTest>(window, output, goldenDir, goldenWrite));
    }
    if (run.smokeStamps) {
        return started(std::make_unique<StampsSmokeTest>(window, output));
    }
    if (run.smokeRemesh) {
        return started(std::make_unique<RemeshSmokeTest>(window, output));
    }
    if (run.smokeGuides) {
        return started(std::make_unique<GuidesSmokeTest>(window, output, goldenDir, goldenWrite));
    }
    if (run.smokeFreeze) {
        return started(std::make_unique<FreezeSmokeTest>(window, output));
    }
    if (run.smokeLayers) {
        return started(std::make_unique<LayersSmokeTest>(window, output));
    }
    if (run.benchLayers) {
        return started(std::make_unique<LayerBenchmark>(window, run.layerOptions));
    }
    if (run.goldenBrushes) {
        return started(std::make_unique<GoldenBrushTest>(window, goldenDir, goldenWrite, output));
    }
    if (run.benchStroke) {
        return started(std::make_unique<StrokeBenchmark>(window, run.strokeOptions));
    }
    if (run.smokeConcurrency || run.smokeQuitMidStroke) {
        using Mode = ConcurrencySmokeTest::Mode;
        return started(std::make_unique<ConcurrencySmokeTest>(
            window, run.smokeConcurrency ? Mode::Concurrency : Mode::QuitMidStroke,
            parser.value(options.smokeConcurrency)));
    }
    if (run.smokeDirtyUpload) {
        return started(std::make_unique<DirtyUploadSmokeTest>(window));
    }
    if (run.bench) {
        return started(std::make_unique<RenderBenchmark>(window, run.benchOptions));
    }
    if (run.smokeRenderThread) {
        return started(std::make_unique<RenderThreadSmokeTest>(window));
    }
    if (run.smokeTablet) {
        return started(std::make_unique<TabletSmokeTest>(window, output));
    }
    if (run.smokeMultires) {
        return started(std::make_unique<MultiresSmokeTest>(window, output));
    }
    if (run.smokeNav) {
        return started(std::make_unique<NavigationSmokeTest>(window, output));
    }
    if (run.smoke) {
        return started(std::make_unique<SmokeTest>(window->viewport(),
                                                   run.smokeRender ? SmokeMode::Render : SmokeMode::Clear));
    }
    return nullptr;
}

} // namespace cumadh::app
