// Cré application entry point.

#include "app/bench_layers.h"
#include "app/bench_paint.h"
#include "app/bench_render.h"
#include "app/bench_stroke.h"
#include "app/check_indicator.h"
#include "app/golden_brushes.h"
#include "app/help/hotkey_sheet.h"
#include "app/help/tutorial_controller.h"
#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/preferences/app_preferences.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "app/recovery.h"
#include "app/recovery_checks.h"
#include "app/recovery_cli.h"
#include "app/smoke_autosave.h"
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
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "bake/tangent_space.h"
#include "core/log/log.h"
#include "core/mesh/tangents.h"
#include "paint/tiled_texture.h"
#include "platform/crash_handler.h"
#include "platform/tablet_api.h"
#include "platform/vulkan_environment.h"

#include <QApplication>
#include <QByteArray>
#include <QCommandLineParser>
#include <QLocale>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTranslator>
#include <QVersionNumber>
#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <cstdio>
#include <memory>

namespace {

// Routes Qt's own diagnostics (qDebug, qWarning, ...) into the same log.
void qtMessageToLog(QtMsgType type, const QMessageLogContext&, const QString& message) {
    const QByteArray text = message.toUtf8();
    switch (type) {
    case QtDebugMsg: spdlog::debug("[Qt] {}", text.constData()); break;
    case QtInfoMsg: spdlog::info("[Qt] {}", text.constData()); break;
    case QtWarningMsg: spdlog::warn("[Qt] {}", text.constData()); break;
    case QtCriticalMsg: spdlog::error("[Qt] {}", text.constData()); break;
    case QtFatalMsg:
        spdlog::critical("[Qt] {}", text.constData());
        cre::logging::flush();
        break;
    }
}

bool createVulkanInstance(QVulkanInstance& instance) {
    // PRD D3: Vulkan 1.3. The device's own version is checked once it is chosen.
    instance.setApiVersion(QVersionNumber(1, 3));
#ifndef NDEBUG
    // Debug builds use the Khronos validation layer when it is installed (Vulkan SDK).
    const QByteArray validation = "VK_LAYER_KHRONOS_validation";
    if (instance.supportedLayers().contains(validation)) {
        instance.setLayers({validation});
        cre::app::installValidationErrorCounter(instance);
        spdlog::info("Vulkan validation layer enabled");
    }
#endif
    if (!instance.create()) {
        spdlog::error("Could not create a Vulkan instance (VkResult {})",
                      static_cast<int>(instance.errorCode()));
        return false;
    }
    return true;
}

// Loads the interface translation for `locale` (English and Irish ship with Cré,
// PRD §5), from the .qm files compiled into the binary under :/i18n.
void installTranslation(QTranslator& translator, const QLocale& locale) {
    if (translator.load(locale, QStringLiteral("cre"), QStringLiteral("_"), QStringLiteral(":/i18n"))) {
        QApplication::installTranslator(&translator);
        spdlog::info("Interface language: {}", translator.language().toStdString());
    } else {
        spdlog::info("No interface translation for {}; using English", locale.name().toStdString());
    }
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    // The platform's style (or -style's) with Cré's check box indicators (check_indicator.h).
    QApplication::setStyle(new cre::app::CheckIndicatorStyle(QApplication::style()->name()));
    QApplication::setApplicationName(QStringLiteral("Cre")); // ASCII: used in file paths
    QApplication::setApplicationDisplayName(QStringLiteral("Cré"));
    QApplication::setApplicationVersion(QStringLiteral(CRE_VERSION));
    // The viewport's tangents are the bake's MikkTSpace (ADR-018): baked normal maps show
    // in the frames they were baked in.
    cre::setTangentGenerator(std::make_shared<cre::bake::MikkTangentGenerator>());

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QApplication::translate("main", "Cré: free, open-source digital sculpting."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("file"),
        QApplication::translate("main", "A mesh file to import or a .cre project to open."),
        QStringLiteral("[file]"));
    const QCommandLineOption smokeOption(
        QStringLiteral("smoke"),
        QApplication::translate("main",
                                "Show the empty viewport, check that it presents frames of the background "
                                "colour, then exit. Exit code 0 means pass."));
    const QCommandLineOption smokeRenderOption(
        QStringLiteral("smoke-render"),
        QApplication::translate("main",
                                "Import <mesh>, check that the viewport draws it (matcap, wireframe, "
                                "grid and ground), report the frame rate, then exit. Exit code 0 means "
                                "pass."),
        QStringLiteral("mesh"));
    const QCommandLineOption smokeNavOption(
        QStringLiteral("smoke-nav"),
        QApplication::translate("main",
                                "Import <mesh>, drive navigation (tumble, track, dolly, wheel, framing, "
                                "pivot, orthographic views, bookmarks) with synthetic input, check the "
                                "camera and the picture after each step, then exit. Exit code 0 means pass."),
        QStringLiteral("mesh"));
    const QCommandLineOption smokeMultiresOption(
        QStringLiteral("smoke-multires"),
        QApplication::translate("main",
                                "Import <mesh>, add subdivision levels with Shift+D, step with Page Up and "
                                "Page Down, edit a lower level and check the edit reaches the higher ones "
                                "with their detail kept, then exit. Exit code 0 means pass."),
        QStringLiteral("mesh"));
    const QCommandLineOption smokeDirtyUploadOption(
        QStringLiteral("smoke-dirty-upload"),
        QApplication::translate("main",
                                "Import <mesh>, subdivide it to level 3, sculpt dabs updated on the GPU "
                                "in part, and check each frame equals a full upload of the level, then "
                                "exit. Exit code 0 means pass."),
        QStringLiteral("mesh"));
    const QCommandLineOption smokeLayersOption(
        QStringLiteral("smoke-layers"),
        QApplication::translate("main",
                                "Sculpt a layer at level 5 of a generated sphere, hide, show and fade it, "
                                "edit level 1 and check the layer's detail is kept, undo everything, then "
                                "exit. Exit code 0 means pass."));
    const QCommandLineOption smokeFreezeOption(
        QStringLiteral("smoke-freeze"),
        QApplication::translate("main",
                                "Freeze a generated sphere from the Mesh > Freeze menu, check the overlay, "
                                "its stripes, hiding and opacity, freeze by curvature, undo everything, "
                                "then exit. Exit code 0 means pass."));
    const QCommandLineOption smokeRemeshOption(
        QStringLiteral("smoke-remesh"),
        QApplication::translate(
            "main", "Remesh a sculpted, generated sphere through Mesh > Remesh, check the new "
                    "mesh and its picture, undo and redo it, then exit. Exit code 0 means pass."));
    const QCommandLineOption smokeGuidesOption(
        QStringLiteral("smoke-guides"),
        QApplication::translate(
            "main", "Draw, mirror and erase guide curves on the generated test head, remesh it without and "
                    "with them, compare the new bases with the golden images (with --golden-dir), then "
                    "exit. Exit code 0 means pass."));
    const QCommandLineOption smokeStampsOption(
        QStringLiteral("smoke-stamps"),
        QApplication::translate(
            "main", "Check the Stamps, Stencils and Brush Presets panels, the stencil's hotkeys and "
                    "overlay, stamped and stencilled strokes, and the panels' layout, then exit. "
                    "Exit code 0 means pass."));
    const QCommandLineOption smokePbrOption(
        QStringLiteral("smoke-pbr"),
        QApplication::translate("main",
                                "Check lit shading: its hotkey, constant-environment and key-light pixels, "
                                "the freeze and stencil overlays over it, UDIM textures and a golden image "
                                "(with --golden-dir), then exit. Exit code 0 means pass."));
    const QCommandLineOption smokePaintOption(
        QStringLiteral("smoke-paint"),
        QApplication::translate(
            "main", "Check texture painting: paint mode, an 8 k Diffuse channel, strokes through the "
                    "pen path, the GPU texture against the composite, undo and redo, a second layer "
                    "and a blend mode, then exit. Exit code 0 means pass."));
    const QCommandLineOption smokeUvOption(
        QStringLiteral("smoke-uv"),
        QApplication::translate(
            "main", "Check Auto UV: unwrap a generated head with symmetry, its UV Layout panel, "
                    "undo and redo, and the question before replacing UVs under paint, then exit. "
                    "Exit code 0 means pass."));
    const QCommandLineOption smokeGpuPaintOption(
        QStringLiteral("smoke-gpu-paint"),
        QApplication::translate("main",
                                "Check GPU texture painting against the CPU reference: every brush, format "
                                "and blend mode, determinism, undo and redo, the display texture, then exit. "
                                "Exit code 0 means pass."));
    const QCommandLineOption paintCpuOption(
        QStringLiteral("paint-cpu"),
        QApplication::translate(
            "main", "Paint on the CPU even where the GPU could (ADR-023): the reference path, for "
                    "benchmarks and comparisons."));
    const QCommandLineOption paintGpuBudgetOption(
        QStringLiteral("paint-gpu-budget"),
        QApplication::translate(
            "main", "Limit GPU painting to <total> MiB in all and <pool> MiB per pool (as "
                    "\"total\" or \"total:pool\"), as on a GPU with less memory (tests, benchmarks)."),
        QStringLiteral("total[:pool]"));
    const QCommandLineOption smokeProjectOption(
        QStringLiteral("smoke-project"),
        QApplication::translate(
            "main", "Save and reopen a project bit for bit, check the unsaved-changes state and "
                    "the refusal while a job runs, extract maps, export FBX and check the dialogs' "
                    "keyboard order, then exit. Exit code 0 means pass."));
    const QCommandLineOption smokeWorkflowOption(
        QStringLiteral("smoke-workflow"),
        QApplication::translate(
            "main", "Import <mesh>, add two subdivision levels, sculpt strokes, save the project as "
                    "workflow.cre in the --smoke-output folder with its fingerprint, then close the "
                    "window. Exit code 0 means pass."),
        QStringLiteral("mesh"));
    const QCommandLineOption smokeWorkflowReopenOption(
        QStringLiteral("smoke-workflow-reopen"),
        QApplication::translate(
            "main", "Open the .cre given as the file argument (saved by --smoke-workflow), check it "
                    "against its fingerprint, then close the window. Exit code 0 means pass."));
    const QCommandLineOption smokeTutorialOption(
        QStringLiteral("smoke-tutorial"),
        QApplication::translate(
            "main", "Start in the first-run state, open the tutorial, do each of its steps through real "
                    "commands and synthetic input, check the panel ends at its last page and the Help menu "
                    "opens the guide, then exit. Exit code 0 means pass."));
    const QCommandLineOption writeHotkeysDocOption(
        QStringLiteral("write-hotkeys-doc"),
        QApplication::translate(
            "main", "Write the hotkey cheat sheet (docs/user/hotkeys.md) from the default bindings "
                    "to <file>, then exit."),
        QStringLiteral("file"));
    const QCommandLineOption benchShadingOption(
        QStringLiteral("bench-shading"),
        QApplication::translate("main", "With --bench-render: 'matcap' (default) or 'lit'."),
        QStringLiteral("mode"), QStringLiteral("matcap"));
    const QCommandLineOption benchTexturedOption(
        QStringLiteral("bench-textured"),
        QApplication::translate("main",
                                "With --bench-render --bench-generate: give the torus UVs and textures."));
    const QCommandLineOption smokeOutputOption(
        QStringLiteral("smoke-output"),
        QApplication::translate(
            "main", "With --smoke-nav, --smoke-tablet, --smoke-multires, --smoke-layers, "
                    "--smoke-freeze, --smoke-remesh, --smoke-guides, --smoke-stamps, "
                    "--smoke-pbr, --smoke-paint, --smoke-uv or --smoke-tutorial: save the checked "
                    "frames or "
                    "panels as PNG files in <dir>. With --smoke-workflow: the folder the "
                    "project is saved in."),
        QStringLiteral("dir"));
    const QCommandLineOption languageOption(
        QStringLiteral("language"),
        QApplication::translate("main",
                                "Interface language, e.g. 'ga' (Irish) or 'en'. Default: the system's."),
        QStringLiteral("code"));
    const QCommandLineOption smokeTabletOption(
        QStringLiteral("smoke-tablet"),
        QApplication::translate("main",
                                "Send synthetic pen, eraser and mouse input to the viewport, check that it "
                                "is recorded and shown in Tablet Diagnostics as sent, then exit. Exit code 0 "
                                "means pass."));
    const QCommandLineOption smokeRenderThreadOption(
        QStringLiteral("smoke-render-thread"),
        QApplication::translate("main",
                                "Stress the viewport's render thread (new scenes, resizes, failed uploads, "
                                "stopping and restarting it, bounded waits) and check it keeps its promises, "
                                "then exit. Exit code 0 means pass."));
    const QCommandLineOption benchOption(
        QStringLiteral("bench-render"),
        QApplication::translate("main",
                                "Viewport benchmark: show [mesh] (or a generated one, see --bench-generate), "
                                "orbit the camera, print frame times as JSON, then exit."));
    const QCommandLineOption benchGenerateOption(
        QStringLiteral("bench-generate"),
        QApplication::translate("main",
                                "With --bench-render: generate a torus of about <triangles> triangles."),
        QStringLiteral("triangles"));
    const QCommandLineOption smokeConcurrencyOption(
        QStringLiteral("smoke-concurrency"),
        QApplication::translate("main",
                                "Hold strokes and undo back behind the mesh lock and check that undo, "
                                "level commands and Import of <mesh> are refused meanwhile, then exit. "
                                "Exit code 0 means pass."),
        QStringLiteral("mesh"));
    const QCommandLineOption smokeQuitMidStrokeOption(
        QStringLiteral("smoke-quit-mid-stroke"),
        QApplication::translate("main",
                                "End the event loop right after a stroke while its worker is still busy "
                                "and check that it is finished before the scene goes. Exit code 0 means "
                                "pass."));
    const QCommandLineOption benchStrokeOption(
        QStringLiteral("bench-stroke"),
        QApplication::translate("main",
                                "Stroke latency benchmark: generate a torus, subdivide it until the shown "
                                "level has at least <faces> faces, draw Sculpt strokes with synthetic pen "
                                "input through the stroke worker, print the latency from pen sample to "
                                "uploaded patch as JSON, undo every stroke, then exit."),
        QStringLiteral("faces"));
    const QCommandLineOption benchPaintOption(
        QStringLiteral("bench-paint"),
        QApplication::translate(
            "main", "Measure paint stroke latency (PRD M4: 8 k paint stroke <= 32 ms) on a plane of "
                    "at least <faces> quads with an 8 k Diffuse channel, print a JSON report, "
                    "then exit."),
        QStringLiteral("faces"));
    const QCommandLineOption benchSideOption(
        QStringLiteral("bench-side"),
        QApplication::translate("main", "With --bench-paint: the channel's texture size (default 8192)."),
        QStringLiteral("texels"), QStringLiteral("8192"));
    const QCommandLineOption benchPenSpeedOption(
        QStringLiteral("bench-pen-speed"),
        QApplication::translate("main", "With --bench-paint: pixels the pen moves per sample (default 10)."),
        QStringLiteral("pixels"), QStringLiteral("10"));
    const QCommandLineOption benchSpacingOption(
        QStringLiteral("bench-spacing"),
        QApplication::translate("main",
                                "With --bench-paint: dab spacing as a fraction of the radius (default: the "
                                "brush's own)."),
        QStringLiteral("fraction"), QStringLiteral("0"));
    const QCommandLineOption benchStrokesOption(
        QStringLiteral("bench-strokes"),
        QApplication::translate("main",
                                "With --bench-stroke or --bench-paint: strokes to draw (default 20)."),
        QStringLiteral("n"), QStringLiteral("20"));
    const QCommandLineOption benchStampOption(
        QStringLiteral("bench-stamp"),
        QApplication::translate("main",
                                "With --bench-stroke: the stamp the Sculpt brush uses (default none)."),
        QStringLiteral("name"));
    const QCommandLineOption benchStencilOption(
        QStringLiteral("bench-stencil"),
        QApplication::translate(
            "main", "With --bench-stroke: a stencil shown tiled over the viewport (default none)."),
        QStringLiteral("name"));
    const QCommandLineOption benchLayersOption(
        QStringLiteral("bench-layers"),
        QApplication::translate("main",
                                "Layer visibility benchmark: generate a torus whose level 5 has at least "
                                "<faces> faces, add 10 sculpted layers there, toggle their visibility, "
                                "print the time from toggle to frame as JSON, then exit."),
        QStringLiteral("faces"));
    const QCommandLineOption benchTogglesOption(
        QStringLiteral("bench-toggles"),
        QApplication::translate("main", "With --bench-layers: visibility toggles to time (default 40)."),
        QStringLiteral("n"), QStringLiteral("40"));
    const QCommandLineOption benchBandOption(
        QStringLiteral("bench-band"),
        QApplication::translate("main",
                                "With --bench-layers: each layer's share of the torus ring, in percent "
                                "(default 15; 100 covers the whole level)."),
        QStringLiteral("percent"), QStringLiteral("15"));
    const QCommandLineOption goldenBrushesOption(
        QStringLiteral("golden-brushes"),
        QApplication::translate("main",
                                "Render each brush's golden stroke on the level-3 sphere and compare the "
                                "frames with the reference images in --golden-dir, then exit. Exit code 0 "
                                "means pass."));
    const QCommandLineOption goldenDirOption(
        QStringLiteral("golden-dir"),
        QApplication::translate(
            "main", "With --golden-brushes, --smoke-pbr or --smoke-guides: the tests/golden directory."),
        QStringLiteral("dir"));
    const QCommandLineOption goldenWriteOption(
        QStringLiteral("golden-write"),
        QApplication::translate(
            "main",
            "With --golden-brushes, --smoke-pbr or --smoke-guides: rewrite the reference images instead "
            "of comparing (tools/regen_golden.py brushes --images, pbr)."));
    const QCommandLineOption benchFramesOption(
        QStringLiteral("bench-frames"),
        QApplication::translate("main", "With --bench-render: frames to measure per phase (default 300)."),
        QStringLiteral("n"), QStringLiteral("300"));
    parser.addOption(smokeOption);
    parser.addOption(paintCpuOption);
    parser.addOption(paintGpuBudgetOption);
    parser.addOption(smokeGpuPaintOption);
    parser.addOption(smokeRenderOption);
    parser.addOption(smokeNavOption);
    parser.addOption(smokeMultiresOption);
    parser.addOption(smokeTabletOption);
    parser.addOption(smokeRenderThreadOption);
    parser.addOption(smokeDirtyUploadOption);
    parser.addOption(smokeLayersOption);
    parser.addOption(smokeFreezeOption);
    parser.addOption(smokeRemeshOption);
    parser.addOption(smokeGuidesOption);
    parser.addOption(smokeStampsOption);
    parser.addOption(smokePbrOption);
    parser.addOption(smokePaintOption);
    parser.addOption(smokeProjectOption);
    parser.addOption(smokeUvOption);
    parser.addOption(smokeWorkflowOption);
    parser.addOption(smokeWorkflowReopenOption);
    parser.addOption(smokeTutorialOption);
    parser.addOption(writeHotkeysDocOption);
    parser.addOption(benchShadingOption);
    parser.addOption(benchTexturedOption);
    parser.addOption(smokeOutputOption);
    parser.addOption(benchOption);
    parser.addOption(benchGenerateOption);
    parser.addOption(benchFramesOption);
    parser.addOption(smokeConcurrencyOption);
    parser.addOption(smokeQuitMidStrokeOption);
    parser.addOption(benchStrokeOption);
    parser.addOption(benchStrokesOption);
    parser.addOption(benchPaintOption);
    parser.addOption(benchSideOption);
    parser.addOption(benchPenSpeedOption);
    parser.addOption(benchSpacingOption);
    parser.addOption(benchStampOption);
    parser.addOption(benchStencilOption);
    parser.addOption(benchLayersOption);
    parser.addOption(benchTogglesOption);
    parser.addOption(benchBandOption);
    parser.addOption(goldenBrushesOption);
    parser.addOption(goldenDirOption);
    parser.addOption(goldenWriteOption);
    parser.addOption(languageOption);
    const cre::app::RecoveryOptions recoveryOptions; // --profile and the autosave/crash tests
    recoveryOptions.addTo(parser);
    parser.process(app);
    const bool smokeClear = parser.isSet(smokeOption);
    const bool smokeRender = parser.isSet(smokeRenderOption);
    const bool smokeNav = parser.isSet(smokeNavOption);
    const bool smokeMultires = parser.isSet(smokeMultiresOption);
    const bool smokeTablet = parser.isSet(smokeTabletOption);
    const bool smokeRenderThread = parser.isSet(smokeRenderThreadOption);
    const bool smokeDirtyUpload = parser.isSet(smokeDirtyUploadOption);
    const bool smokeConcurrency = parser.isSet(smokeConcurrencyOption);
    const bool smokeQuitMidStroke = parser.isSet(smokeQuitMidStrokeOption);
    const bool bench = parser.isSet(benchOption);
    const bool benchStroke = parser.isSet(benchStrokeOption);
    const bool benchPaint = parser.isSet(benchPaintOption);
    const bool smokeLayers = parser.isSet(smokeLayersOption);
    const bool smokeFreeze = parser.isSet(smokeFreezeOption);
    const bool smokeRemesh = parser.isSet(smokeRemeshOption);
    const bool smokeGuides = parser.isSet(smokeGuidesOption);
    const bool smokeStamps = parser.isSet(smokeStampsOption);
    const bool smokePbr = parser.isSet(smokePbrOption);
    const bool smokePaint = parser.isSet(smokePaintOption);
    const bool smokeGpuPaint = parser.isSet(smokeGpuPaintOption);
    const bool smokeProject = parser.isSet(smokeProjectOption);
    const bool smokeUv = parser.isSet(smokeUvOption);
    const bool smokeWorkflow = parser.isSet(smokeWorkflowOption);
    const bool smokeWorkflowReopen = parser.isSet(smokeWorkflowReopenOption);
    const bool benchLayers = parser.isSet(benchLayersOption);
    const bool goldenBrushes = parser.isSet(goldenBrushesOption);
    const bool smokeTutorial = parser.isSet(smokeTutorialOption);
    const bool writeHotkeysDoc = parser.isSet(writeHotkeysDocOption);
    const bool smoke = smokeClear || smokeRender || smokeNav || smokeMultires || smokeTablet ||
                       smokeRenderThread || smokeDirtyUpload || smokeConcurrency || smokeQuitMidStroke ||
                       bench || benchStroke || goldenBrushes || smokeLayers || benchLayers || smokeFreeze ||
                       smokeStamps || smokePbr || smokePaint || benchPaint || smokeProject || smokeGpuPaint ||
                       smokeUv || smokeRemesh || smokeGuides || smokeWorkflow || smokeWorkflowReopen ||
                       recoveryOptions.smoke(parser) || smokeTutorial || writeHotkeysDoc;

    cre::app::BenchOptions benchOptions;
    if (bench) {
        bool triangleCountOk = true;
        bool framesOk = true;
        benchOptions.meshPath = parser.positionalArguments().value(0);
        if (parser.isSet(benchGenerateOption)) {
            benchOptions.generateTriangles = parser.value(benchGenerateOption).toULongLong(&triangleCountOk);
        }
        benchOptions.frames = parser.value(benchFramesOption).toInt(&framesOk);
        const QString shading = parser.value(benchShadingOption);
        benchOptions.lit = shading == QStringLiteral("lit");
        benchOptions.textured = parser.isSet(benchTexturedOption);
        if (!triangleCountOk || !framesOk || benchOptions.frames < 1 ||
            (benchOptions.meshPath.isEmpty() == (benchOptions.generateTriangles == 0)) ||
            (!benchOptions.lit && shading != QStringLiteral("matcap")) ||
            (benchOptions.textured && benchOptions.generateTriangles == 0)) {
            std::fputs("cre --bench-render: give either a mesh file or --bench-generate <triangles>, "
                       "--bench-frames >= 1, --bench-shading matcap or lit, and --bench-textured only with "
                       "--bench-generate\n",
                       stderr);
            return 2;
        }
    }

    cre::app::StrokeBenchOptions strokeOptions;
    if (benchStroke) {
        bool facesOk = true;
        bool strokesOk = true;
        strokeOptions.minimumFaces = parser.value(benchStrokeOption).toULongLong(&facesOk);
        strokeOptions.strokes = parser.value(benchStrokesOption).toInt(&strokesOk);
        strokeOptions.stamp = parser.value(benchStampOption);
        strokeOptions.stencil = parser.value(benchStencilOption);
        if (!facesOk || !strokesOk || strokeOptions.minimumFaces == 0 || strokeOptions.strokes < 1) {
            std::fputs("cre --bench-stroke: give the level's face count (> 0) and --bench-strokes >= 1\n",
                       stderr);
            return 2;
        }
    }
    cre::app::PaintBenchOptions paintOptions;
    if (benchPaint) {
        bool facesOk = true;
        bool strokesOk = true;
        bool sideOk = true;
        paintOptions.faces = parser.value(benchPaintOption).toULongLong(&facesOk);
        paintOptions.strokes = parser.value(benchStrokesOption).toInt(&strokesOk);
        paintOptions.side = parser.value(benchSideOption).toInt(&sideOk);
        bool speedOk = true;
        bool spacingOk = true;
        paintOptions.pixelsPerSample = parser.value(benchPenSpeedOption).toFloat(&speedOk);
        paintOptions.spacing = parser.value(benchSpacingOption).toFloat(&spacingOk);
        sideOk = sideOk && speedOk && spacingOk && paintOptions.pixelsPerSample > 0.0f &&
                 paintOptions.spacing >= 0.0f;
        if (!facesOk || !strokesOk || !sideOk || paintOptions.faces == 0 || paintOptions.strokes < 1 ||
            !cre::paint::TiledTexture::validSide(paintOptions.side)) {
            std::fputs("cre --bench-paint: give the plane's quad count (> 0), --bench-strokes >= 1 and "
                       "--bench-side a power of two from 512 to 8192\n",
                       stderr);
            return 2;
        }
    }
    cre::app::LayerBenchOptions layerOptions;
    if (benchLayers) {
        bool facesOk = true;
        bool togglesOk = true;
        bool bandOk = true;
        layerOptions.minimumFaces = parser.value(benchLayersOption).toULongLong(&facesOk);
        layerOptions.toggles = parser.value(benchTogglesOption).toInt(&togglesOk);
        layerOptions.band = parser.value(benchBandOption).toFloat(&bandOk) / 100.0f;
        if (!facesOk || !togglesOk || !bandOk || layerOptions.minimumFaces == 0 || layerOptions.toggles < 1 ||
            !(layerOptions.band > 0.0f && layerOptions.band <= 1.0f)) {
            std::fputs("cre --bench-layers: give the level's face count (> 0), --bench-toggles >= 1 and "
                       "--bench-band in (0, 100]\n",
                       stderr);
            return 2;
        }
    }
    if (smokeWorkflow && !parser.isSet(smokeOutputOption)) {
        std::fputs("cre --smoke-workflow: give --smoke-output <dir>, the folder to save the project in\n",
                   stderr);
        return 2;
    }
    if (smokeWorkflowReopen &&
        !parser.positionalArguments().value(0).endsWith(QStringLiteral(".cre"), Qt::CaseInsensitive)) {
        std::fputs("cre --smoke-workflow-reopen: give the .cre file saved by --smoke-workflow\n", stderr);
        return 2;
    }
    if (goldenBrushes && !parser.isSet(goldenDirOption)) {
        std::fputs("cre --golden-brushes: give --golden-dir <tests/golden>\n", stderr);
        return 2;
    }

    if (recoveryOptions.missingProfile(parser)) {
        std::fputs("cre: --crash-test, --recover-test and the autosave smoke tests need --profile <dir>\n",
                   stderr);
        return 2;
    }
    if (parser.isSet(recoveryOptions.profile)) {
        cre::app::setProfileDirectory(parser.value(recoveryOptions.profile));
    }
    if (smoke) {
        // Keep the user's hotkeys, preferences and log out of scripted runs, and the
        // runs' changes out of them: everything goes to Qt's separate test locations.
        QStandardPaths::setTestModeEnabled(true);
    }
    const QString dataDir = cre::app::dataDirectory();
    cre::logging::init(cre::app::toPath(dataDir) / "logs" / "cre.log");
    cre::platform::installCrashHandler(cre::app::toPath(dataDir) / "crashes");
    qInstallMessageHandler(&qtMessageToLog);
    spdlog::info("Cré {} starting{}", CRE_VERSION, smoke ? " in smoke-test mode" : "");
    if (parser.isSet(recoveryOptions.crashTest) || parser.isSet(recoveryOptions.recoverTest)) {
        cre::app::RecoverySession session(dataDir); // headless (recovery_checks.h)
        return parser.isSet(recoveryOptions.crashTest) ? cre::app::runCrashTest(session)
                                                       : cre::app::runRecoverTest(session);
    }

    // The cheat sheet comes from the default bindings, which the main window registers; in
    // English (before any translation) and without Vulkan: the window is never shown.
    if (writeHotkeysDoc) {
        QVulkanInstance unused;
        cre::app::MainWindow window(&unused);
        QString error;
        if (!cre::app::writeHotkeySheet(*window.hotkeys(), parser.value(writeHotkeysDocOption), &error)) {
            std::fprintf(stderr, "cre --write-hotkeys-doc: %s\n", error.toUtf8().constData());
            return 1;
        }
        return 0;
    }

    QTranslator translator;
    installTranslation(translator, parser.isSet(languageOption) ? QLocale(parser.value(languageOption))
                                                                : QLocale::system());

    // Before any Vulkan call: MoltenVK must not compile the paint shaders with fast math.
    if (const char* set = cre::platform::prepareVulkanEnvironment(); *set != 0) {
        spdlog::info("Vulkan environment: {}", set);
    }
    QVulkanInstance vulkan; // must outlive every window that renders with it
    if (!createVulkanInstance(vulkan)) {
        if (smoke) {
            cre::app::reportSmokeResult(cre::app::SmokeResult::NoVulkan,
                                        QStringLiteral("FAIL, no Vulkan instance could be created"));
            return static_cast<int>(cre::app::SmokeResult::NoVulkan);
        }
        QMessageBox::critical(
            nullptr, QStringLiteral("Cré"),
            QApplication::translate("main", "Cré could not start Vulkan. Please install or update "
                                            "the graphics driver; Cré needs a Vulkan-capable GPU."));
        return 1;
    }

    // Preferences > Tablet (platform/tablet_api.h); scripted runs keep Qt's default.
    if (!smoke) {
        cre::platform::setTabletApi(cre::app::loadTabletApi());
    }
    // The session marker and autosave folders (ADR-028): every normal run, and the autosave
    // smoke tests; other scripted runs take none, so a crashed test never prompts another.
    std::unique_ptr<cre::app::RecoverySession> session;
    if (!smoke || recoveryOptions.smoke(parser)) {
        session = std::make_unique<cre::app::RecoverySession>(dataDir);
    }
    cre::app::MainWindow window(&vulkan);
    window.paint()->setGpuPaintingAllowed(!parser.isSet(paintCpuOption));
    if (parser.isSet(paintGpuBudgetOption)) {
        const QStringList parts = parser.value(paintGpuBudgetOption).split(QLatin1Char(':'));
        constexpr VkDeviceSize kMiB = VkDeviceSize{1} << 20;
        cre::render::PaintBudgetOverride budget;
        budget.budgetBytes = parts.value(0).toULongLong() * kMiB;
        budget.poolBytes = parts.value(1).toULongLong() * kMiB;
        window.viewport()->setPaintBudgetOverride(budget);
    }
    window.setTabletApiInUse(cre::platform::activeTabletApi());
    window.show();
    if (session != nullptr) {
        window.startSession(session.get());
    }

    const QString meshPath = smokeRender        ? parser.value(smokeRenderOption)
                             : smokeNav         ? parser.value(smokeNavOption)
                             : smokeMultires    ? parser.value(smokeMultiresOption)
                             : smokeDirtyUpload ? parser.value(smokeDirtyUploadOption)
                             : smokeWorkflow    ? parser.value(smokeWorkflowOption)
                             : bench || benchStroke || goldenBrushes || smokeConcurrency ||
                                     smokeQuitMidStroke || smokeLayers || benchLayers || smokeFreeze ||
                                     smokeStamps || smokePbr || smokePaint || benchPaint || smokeProject ||
                                     smokeGpuPaint || smokeUv || smokeRemesh || smokeGuides || smokeTutorial ||
                                     recoveryOptions.smoke(parser)
                                 ? QString() // the benchmarks and these tests make their own
                                 : parser.positionalArguments().value(0);
    // A .cre given on the command line (Explorer's open verb for the file type the Windows
    // installer registers, packaging/windows) is opened as a project, not imported; so is the
    // one --smoke-workflow-reopen checks, on this same path.
    if ((!smoke || smokeWorkflowReopen) && meshPath.endsWith(QStringLiteral(".cre"), Qt::CaseInsensitive)) {
        window.project()->open(meshPath);
    } else if (!meshPath.isEmpty()) {
        QString error;
        if (!window.importMeshFile(meshPath, &error)) {
            if (smoke) {
                cre::app::reportSmokeResult(cre::app::SmokeResult::ImportFailed,
                                            QStringLiteral("FAIL, ") + error);
                return static_cast<int>(cre::app::SmokeResult::ImportFailed);
            }
            QMessageBox::warning(&window, QStringLiteral("Cré"), error);
        }
    }

    std::unique_ptr<cre::app::SmokeTest> smokeTest;
    std::unique_ptr<cre::app::NavigationSmokeTest> navigationTest;
    std::unique_ptr<cre::app::MultiresSmokeTest> multiresTest;
    std::unique_ptr<cre::app::TabletSmokeTest> tabletTest;
    std::unique_ptr<cre::app::RenderThreadSmokeTest> renderThreadTest;
    std::unique_ptr<cre::app::RenderBenchmark> benchmark;
    std::unique_ptr<cre::app::DirtyUploadSmokeTest> dirtyUploadTest;
    std::unique_ptr<cre::app::ConcurrencySmokeTest> concurrencyTest;
    std::unique_ptr<cre::app::StrokeBenchmark> strokeBenchmark;
    std::unique_ptr<cre::app::GoldenBrushTest> goldenTest;
    std::unique_ptr<cre::app::LayersSmokeTest> layersTest;
    std::unique_ptr<cre::app::FreezeSmokeTest> freezeTest;
    std::unique_ptr<cre::app::RemeshSmokeTest> remeshTest;
    std::unique_ptr<cre::app::GuidesSmokeTest> guidesTest;
    std::unique_ptr<cre::app::LayerBenchmark> layerBenchmark;
    std::unique_ptr<cre::app::StampsSmokeTest> stampsTest;
    std::unique_ptr<cre::app::PbrSmokeTest> pbrTest;
    std::unique_ptr<cre::app::PaintSmokeTest> paintTest;
    std::unique_ptr<cre::app::GpuPaintSmokeTest> gpuPaintTest;
    std::unique_ptr<cre::app::PaintBenchmark> paintBenchmark;
    std::unique_ptr<cre::app::ProjectSmokeTest> projectTest;
    std::unique_ptr<cre::app::UvSmokeTest> uvTest;
    std::unique_ptr<cre::app::WorkflowSmokeTest> workflowTest;
    std::unique_ptr<cre::app::AutosaveSmokeTest> autosaveTest;
    std::unique_ptr<cre::app::TutorialSmokeTest> tutorialTest;
    if (!smoke && meshPath.isEmpty()) {
        window.tutorial()->startIfFirstRun(); // first launch: the tutorial scene and panel
    }
    if (recoveryOptions.smoke(parser)) {
        autosaveTest = std::make_unique<cre::app::AutosaveSmokeTest>(
            &window, parser.isSet(recoveryOptions.smokeAutosave)
                         ? cre::app::AutosaveSmokeTest::Mode::Crash
                         : cre::app::AutosaveSmokeTest::Mode::Recover);
        autosaveTest->start();
    } else if (smokeTutorial) {
        tutorialTest =
            std::make_unique<cre::app::TutorialSmokeTest>(&window, parser.value(smokeOutputOption));
        tutorialTest->start();
    } else if (smokeWorkflow || smokeWorkflowReopen) {
        using Mode = cre::app::WorkflowSmokeTest::Mode;
        workflowTest = std::make_unique<cre::app::WorkflowSmokeTest>(
            &window, smokeWorkflow ? Mode::Sculpt : Mode::Reopen,
            smokeWorkflow ? parser.value(smokeOutputOption) : meshPath);
        workflowTest->start();
    } else if (smokeUv) {
        uvTest = std::make_unique<cre::app::UvSmokeTest>(&window, parser.value(smokeOutputOption));
        uvTest->start();
    } else if (benchPaint) {
        paintBenchmark = std::make_unique<cre::app::PaintBenchmark>(&window, paintOptions);
        paintBenchmark->start();
    } else if (smokeGpuPaint) {
        gpuPaintTest = std::make_unique<cre::app::GpuPaintSmokeTest>(&window);
        gpuPaintTest->start();
    } else if (smokePaint) {
        paintTest = std::make_unique<cre::app::PaintSmokeTest>(&window, parser.value(smokeOutputOption));
        paintTest->start();
    } else if (smokeProject) {
        projectTest = std::make_unique<cre::app::ProjectSmokeTest>(&window);
        projectTest->start();
    } else if (smokePbr) {
        pbrTest = std::make_unique<cre::app::PbrSmokeTest>(&window, parser.value(smokeOutputOption),
                                                           parser.value(goldenDirOption),
                                                           parser.isSet(goldenWriteOption));
        pbrTest->start();
    } else if (smokeStamps) {
        stampsTest = std::make_unique<cre::app::StampsSmokeTest>(&window, parser.value(smokeOutputOption));
        stampsTest->start();
    } else if (smokeRemesh) {
        remeshTest = std::make_unique<cre::app::RemeshSmokeTest>(&window, parser.value(smokeOutputOption));
        remeshTest->start();
    } else if (smokeGuides) {
        guidesTest = std::make_unique<cre::app::GuidesSmokeTest>(&window, parser.value(smokeOutputOption),
                                                                 parser.value(goldenDirOption),
                                                                 parser.isSet(goldenWriteOption));
        guidesTest->start();
    } else if (smokeFreeze) {
        freezeTest = std::make_unique<cre::app::FreezeSmokeTest>(&window, parser.value(smokeOutputOption));
        freezeTest->start();
    } else if (smokeLayers) {
        layersTest = std::make_unique<cre::app::LayersSmokeTest>(&window, parser.value(smokeOutputOption));
        layersTest->start();
    } else if (benchLayers) {
        layerBenchmark = std::make_unique<cre::app::LayerBenchmark>(&window, layerOptions);
        layerBenchmark->start();
    } else if (goldenBrushes) {
        goldenTest = std::make_unique<cre::app::GoldenBrushTest>(&window, parser.value(goldenDirOption),
                                                                 parser.isSet(goldenWriteOption),
                                                                 parser.value(smokeOutputOption));
        goldenTest->start();
    } else if (benchStroke) {
        strokeBenchmark = std::make_unique<cre::app::StrokeBenchmark>(&window, strokeOptions);
        strokeBenchmark->start();
    } else if (smokeConcurrency || smokeQuitMidStroke) {
        using Mode = cre::app::ConcurrencySmokeTest::Mode;
        concurrencyTest = std::make_unique<cre::app::ConcurrencySmokeTest>(
            &window, smokeConcurrency ? Mode::Concurrency : Mode::QuitMidStroke,
            parser.value(smokeConcurrencyOption));
        concurrencyTest->start();
    } else if (smokeDirtyUpload) {
        dirtyUploadTest = std::make_unique<cre::app::DirtyUploadSmokeTest>(&window);
        dirtyUploadTest->start();
    } else if (bench) {
        benchmark = std::make_unique<cre::app::RenderBenchmark>(&window, benchOptions);
        benchmark->start();
    } else if (smokeRenderThread) {
        renderThreadTest = std::make_unique<cre::app::RenderThreadSmokeTest>(&window);
        renderThreadTest->start();
    } else if (smokeTablet) {
        tabletTest = std::make_unique<cre::app::TabletSmokeTest>(&window, parser.value(smokeOutputOption));
        tabletTest->start();
    } else if (smokeMultires) {
        multiresTest =
            std::make_unique<cre::app::MultiresSmokeTest>(&window, parser.value(smokeOutputOption));
        multiresTest->start();
    } else if (smokeNav) {
        navigationTest =
            std::make_unique<cre::app::NavigationSmokeTest>(&window, parser.value(smokeOutputOption));
        navigationTest->start();
    } else if (smoke) {
        smokeTest = std::make_unique<cre::app::SmokeTest>(
            window.viewport(), smokeRender ? cre::app::SmokeMode::Render : cre::app::SmokeMode::Clear);
        smokeTest->start();
    }

    const int exitCode = QApplication::exec();
    // The event loop may end without the window closing (a smoke test, the session
    // ending): join the stroke worker and level jobs now, while the log still runs and
    // before anything is destroyed (MainWindow::stopBackgroundWork).
    window.stopBackgroundWork();
    if (session != nullptr) {
        session->endCleanly(); // a clean exit: this session's autosaves and marker go
    }
    spdlog::info("Cré exiting with code {}", exitCode);
    cre::logging::flush();
    return exitCode;
}
