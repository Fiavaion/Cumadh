#include "app/smoke_cli.h"

#include "app/recovery_cli.h"
#include "paint/tiled_texture.h"

#include <QApplication>

#include <cstdio>

namespace cumadh::app {

SmokeOptions::SmokeOptions()
    : smoke(QStringLiteral("smoke"),
            QApplication::translate(
                "main", "Show the empty viewport, check that it presents frames of the background "
                        "colour, then exit. Exit code 0 means pass.")),
      smokeRender(QStringLiteral("smoke-render"),
                  QApplication::translate(
                      "main", "Import <mesh>, check that the viewport draws it (matcap, wireframe, "
                              "grid and ground), report the frame rate, then exit. Exit code 0 means "
                              "pass."),
                  QStringLiteral("mesh")),
      smokeNav(QStringLiteral("smoke-nav"),
               QApplication::translate(
                   "main", "Import <mesh>, drive navigation (tumble, track, dolly, wheel, framing, "
                           "pivot, orthographic views, bookmarks) with synthetic input, check the "
                           "camera and the picture after each step, then exit. Exit code 0 means pass."),
               QStringLiteral("mesh")),
      smokeMultires(QStringLiteral("smoke-multires"),
                    QApplication::translate(
                        "main", "Import <mesh>, add subdivision levels with Shift+D, step with Page Up and "
                                "Page Down, edit a lower level and check the edit reaches the higher ones "
                                "with their detail kept, then exit. Exit code 0 means pass."),
                    QStringLiteral("mesh")),
      smokeDirtyUpload(QStringLiteral("smoke-dirty-upload"),
                       QApplication::translate(
                           "main", "Import <mesh>, subdivide it to level 3, sculpt dabs updated on the GPU "
                                   "in part, and check each frame equals a full upload of the level, then "
                                   "exit. Exit code 0 means pass."),
                       QStringLiteral("mesh")),
      smokeLayers(QStringLiteral("smoke-layers"),
                  QApplication::translate(
                      "main", "Sculpt a layer at level 5 of a generated sphere, hide, show and fade it, "
                              "edit level 1 and check the layer's detail is kept, undo everything, then "
                              "exit. Exit code 0 means pass.")),
      smokeFreeze(QStringLiteral("smoke-freeze"),
                  QApplication::translate(
                      "main", "Freeze a generated sphere from the Mesh > Freeze menu, check the overlay, "
                              "its stripes, hiding and opacity, freeze by curvature, undo everything, "
                              "then exit. Exit code 0 means pass.")),
      smokeRemesh(QStringLiteral("smoke-remesh"),
                  QApplication::translate(
                      "main", "Remesh a sculpted, generated sphere through Mesh > Remesh, check the new "
                              "mesh and its picture, undo and redo it, then exit. Exit code 0 means pass.")),
      smokeGuides(QStringLiteral("smoke-guides"),
                  QApplication::translate(
                      "main",
                      "Draw, mirror and erase guide curves on the generated test head, remesh it without and "
                      "with them, compare the new bases with the golden images (with --golden-dir), then "
                      "exit. Exit code 0 means pass.")),
      smokeStamps(QStringLiteral("smoke-stamps"),
                  QApplication::translate(
                      "main",
                      "Check the Stamps, Stencils and Brush Presets panels, the stencil's hotkeys and "
                      "overlay, stamped and stencilled strokes, and the panels' layout, then exit. "
                      "Exit code 0 means pass.")),
      smokePbr(QStringLiteral("smoke-pbr"),
               QApplication::translate(
                   "main", "Check lit shading: its hotkey, constant-environment and key-light pixels, "
                           "the freeze and stencil overlays over it, UDIM textures and a golden image "
                           "(with --golden-dir), then exit. Exit code 0 means pass.")),
      smokePaint(QStringLiteral("smoke-paint"),
                 QApplication::translate(
                     "main",
                     "Check texture painting: paint mode, an 8 k Diffuse channel, strokes through the "
                     "pen path, the GPU texture against the composite, undo and redo, a second layer "
                     "and a blend mode, then exit. Exit code 0 means pass.")),
      smokeUv(QStringLiteral("smoke-uv"),
              QApplication::translate(
                  "main", "Check Auto UV: unwrap a generated head with symmetry, its UV Layout panel, "
                          "undo and redo, and the question before replacing UVs under paint, then exit. "
                          "Exit code 0 means pass.")),
      smokeGpuPaint(QStringLiteral("smoke-gpu-paint"),
                    QApplication::translate(
                        "main", "Check GPU texture painting against the CPU reference: every brush, format "
                                "and blend mode, determinism, undo and redo, the display texture, then exit. "
                                "Exit code 0 means pass.")),
      paintCpu(QStringLiteral("paint-cpu"),
               QApplication::translate(
                   "main", "Paint on the CPU even where the GPU could (ADR-023): the reference path, for "
                           "benchmarks and comparisons.")),
      paintGpuBudget(QStringLiteral("paint-gpu-budget"),
                     QApplication::translate(
                         "main",
                         "Limit GPU painting to <total> MiB in all and <pool> MiB per pool (as "
                         "\"total\" or \"total:pool\"), as on a GPU with less memory (tests, benchmarks)."),
                     QStringLiteral("total[:pool]")),
      presentMode(QStringLiteral("present-mode"),
                  QApplication::translate(
                      "main", "The viewport's present mode: auto (mailbox where the display offers it, else "
                              "fifo; the default), fifo, mailbox or immediate (tears). For tests and "
                              "benchmarks (ADR-032)."),
                  QStringLiteral("mode"), QStringLiteral("auto")),
      paceHz(QStringLiteral("pace-hz"),
             QApplication::translate(
                 "main", "Pace the viewport as if its screen refreshed <hz> times a second, e.g. 60 to "
                         "measure a lab monitor's pacing on a faster screen (tests and benchmarks)."),
             QStringLiteral("hz")),
      smokeProject(QStringLiteral("smoke-project"),
                   QApplication::translate(
                       "main",
                       "Save and reopen a project bit for bit, check the unsaved-changes state and "
                       "the refusal while a job runs, extract maps, export FBX and check the dialogs' "
                       "keyboard order, then exit. Exit code 0 means pass.")),
      smokeWorkflow(QStringLiteral("smoke-workflow"),
                    QApplication::translate(
                        "main",
                        "Import <mesh>, add two subdivision levels, sculpt strokes, save the project as "
                        "workflow.cumadh in the --smoke-output folder with its fingerprint, then close the "
                        "window. Exit code 0 means pass."),
                    QStringLiteral("mesh")),
      smokeWorkflowReopen(
          QStringLiteral("smoke-workflow-reopen"),
          QApplication::translate(
              "main", "Open the .cumadh given as the file argument (saved by --smoke-workflow), check it "
                      "against its fingerprint, then close the window. Exit code 0 means pass.")),
      smokeTutorial(
          QStringLiteral("smoke-tutorial"),
          QApplication::translate(
              "main", "Start in the first-run state, open the tutorial, do each of its steps through real "
                      "commands and synthetic input, check the panel ends at its last page and the Help menu "
                      "opens the guide, then exit. Exit code 0 means pass.")),
      writeHotkeysDoc(QStringLiteral("write-hotkeys-doc"),
                      QApplication::translate(
                          "main",
                          "Write the hotkey cheat sheet (docs/user/hotkeys.md) from the default bindings "
                          "to <file>, then exit."),
                      QStringLiteral("file")),
      benchShading(
          QStringLiteral("bench-shading"),
          QApplication::translate("main", "With --bench-render: 'matcap' (default), 'lit' or 'flat'."),
          QStringLiteral("mode"), QStringLiteral("matcap")),
      benchTextured(QStringLiteral("bench-textured"),
                    QApplication::translate(
                        "main", "With --bench-render --bench-generate: give the torus UVs and textures.")),
      benchFilters(QStringLiteral("bench-filters"),
                   QApplication::translate("main",
                                           "With --bench-render: the viewport filters to measure: 'none' "
                                           "(default), 'ao', 'cavity' or 'both'."),
                   QStringLiteral("filters"), QStringLiteral("none")),
      benchViewport(QStringLiteral("bench-viewport"),
                    QApplication::translate("main",
                                            "With --bench-render: the viewport's size in pixels, such as "
                                            "1920x1080 (default: the window's)."),
                    QStringLiteral("size")),
      smokeOutput(QStringLiteral("smoke-output"),
                  QApplication::translate(
                      "main", "With --smoke-nav, --smoke-tablet, --smoke-multires, --smoke-layers, "
                              "--smoke-freeze, --smoke-remesh, --smoke-guides, --smoke-stamps, "
                              "--smoke-pbr, --smoke-paint, --smoke-uv, --smoke-project or "
                              "--smoke-tutorial: save the checked frames or panels as PNG files in "
                              "<dir>. With --smoke-workflow: the folder the project is saved in."),
                  QStringLiteral("dir")),
      smokeTablet(QStringLiteral("smoke-tablet"),
                  QApplication::translate(
                      "main", "Send synthetic pen, eraser and mouse input to the viewport, check that it "
                              "is recorded and shown in Tablet Diagnostics as sent, then exit. Exit code 0 "
                              "means pass.")),
      smokeRenderThread(QStringLiteral("smoke-render-thread"),
                        QApplication::translate(
                            "main",
                            "Stress the viewport's render thread (new scenes, resizes, failed uploads, "
                            "stopping and restarting it, bounded waits) and check it keeps its promises, "
                            "then exit. Exit code 0 means pass.")),
      benchRender(QStringLiteral("bench-render"),
                  QApplication::translate(
                      "main", "Viewport benchmark: show [mesh] (or a generated one, see --bench-generate), "
                              "orbit the camera, print frame times as JSON, then exit.")),
      benchGenerate(QStringLiteral("bench-generate"),
                    QApplication::translate(
                        "main", "With --bench-render: generate a torus of about <triangles> triangles."),
                    QStringLiteral("triangles")),
      smokeConcurrency(QStringLiteral("smoke-concurrency"),
                       QApplication::translate(
                           "main", "Hold strokes and undo back behind the mesh lock and check that undo, "
                                   "level commands and Import of <mesh> are refused meanwhile, then exit. "
                                   "Exit code 0 means pass."),
                       QStringLiteral("mesh")),
      smokeQuitMidStroke(QStringLiteral("smoke-quit-mid-stroke"),
                         QApplication::translate(
                             "main", "End the event loop right after a stroke while its worker is still busy "
                                     "and check that it is finished before the scene goes. Exit code 0 means "
                                     "pass.")),
      benchStroke(QStringLiteral("bench-stroke"),
                  QApplication::translate(
                      "main", "Stroke latency benchmark: generate a torus, subdivide it until the shown "
                              "level has at least <faces> faces, draw Sculpt strokes with synthetic pen "
                              "input through the stroke worker, print the latency from pen sample to "
                              "uploaded patch as JSON, undo every stroke, then exit."),
                  QStringLiteral("faces")),
      benchPaint(QStringLiteral("bench-paint"),
                 QApplication::translate(
                     "main", "Measure paint stroke latency (PRD M4: 8 k paint stroke <= 32 ms) on a plane of "
                             "at least <faces> quads with an 8 k Diffuse channel, print a JSON report, "
                             "then exit."),
                 QStringLiteral("faces")),
      benchSide(
          QStringLiteral("bench-side"),
          QApplication::translate("main", "With --bench-paint: the channel's texture size (default 8192)."),
          QStringLiteral("texels"), QStringLiteral("8192")),
      benchPenSpeed(QStringLiteral("bench-pen-speed"),
                    QApplication::translate(
                        "main", "With --bench-paint: pixels the pen moves per sample (default 10)."),
                    QStringLiteral("pixels"), QStringLiteral("10")),
      benchSpacing(QStringLiteral("bench-spacing"),
                   QApplication::translate(
                       "main", "With --bench-paint: dab spacing as a fraction of the radius (default: the "
                               "brush's own)."),
                   QStringLiteral("fraction"), QStringLiteral("0")),
      benchStrokes(QStringLiteral("bench-strokes"),
                   QApplication::translate(
                       "main", "With --bench-stroke or --bench-paint: strokes to draw (default 20)."),
                   QStringLiteral("n"), QStringLiteral("20")),
      benchStamp(QStringLiteral("bench-stamp"),
                 QApplication::translate(
                     "main", "With --bench-stroke: the stamp the Sculpt brush uses (default none)."),
                 QStringLiteral("name")),
      benchStencil(
          QStringLiteral("bench-stencil"),
          QApplication::translate(
              "main", "With --bench-stroke: a stencil shown tiled over the viewport (default none)."),
          QStringLiteral("name")),
      benchScreen(QStringLiteral("bench-screen"),
                  QApplication::translate(
                      "main", "With --bench-stroke or --bench-paint: the screen to measure on, by index or "
                              "part of its name (default: the one with the highest refresh rate)."),
                  QStringLiteral("screen")),
      benchLayers(QStringLiteral("bench-layers"),
                  QApplication::translate(
                      "main", "Layer visibility benchmark: generate a torus whose level 5 has at least "
                              "<faces> faces, add 10 sculpted layers there, toggle their visibility, "
                              "print the time from toggle to frame as JSON, then exit."),
                  QStringLiteral("faces")),
      benchToggles(
          QStringLiteral("bench-toggles"),
          QApplication::translate("main", "With --bench-layers: visibility toggles to time (default 40)."),
          QStringLiteral("n"), QStringLiteral("40")),
      benchBand(QStringLiteral("bench-band"),
                QApplication::translate(
                    "main", "With --bench-layers: each layer's share of the torus ring, in percent "
                            "(default 15; 100 covers the whole level)."),
                QStringLiteral("percent"), QStringLiteral("15")),
      goldenBrushes(QStringLiteral("golden-brushes"),
                    QApplication::translate(
                        "main", "Render each brush's golden stroke on the level-3 sphere and compare the "
                                "frames with the reference images in --golden-dir, then exit. Exit code 0 "
                                "means pass.")),
      goldenDir(
          QStringLiteral("golden-dir"),
          QApplication::translate(
              "main", "With --golden-brushes, --smoke-pbr or --smoke-guides: the tests/golden directory."),
          QStringLiteral("dir")),
      goldenWrite(
          QStringLiteral("golden-write"),
          QApplication::translate(
              "main",
              "With --golden-brushes, --smoke-pbr or --smoke-guides: rewrite the reference images instead "
              "of comparing (tools/regen_golden.py brushes --images, pbr).")),
      benchFrames(
          QStringLiteral("bench-frames"),
          QApplication::translate("main", "With --bench-render: frames to measure per phase (default 300)."),
          QStringLiteral("n"), QStringLiteral("300")) {}

void SmokeOptions::addTo(QCommandLineParser& parser) const {
    parser.addOption(smoke);
    parser.addOption(paintCpu);
    parser.addOption(paintGpuBudget);
    parser.addOption(presentMode);
    parser.addOption(paceHz);
    parser.addOption(smokeGpuPaint);
    parser.addOption(smokeRender);
    parser.addOption(smokeNav);
    parser.addOption(smokeMultires);
    parser.addOption(smokeTablet);
    parser.addOption(smokeRenderThread);
    parser.addOption(smokeDirtyUpload);
    parser.addOption(smokeLayers);
    parser.addOption(smokeFreeze);
    parser.addOption(smokeRemesh);
    parser.addOption(smokeGuides);
    parser.addOption(smokeStamps);
    parser.addOption(smokePbr);
    parser.addOption(smokePaint);
    parser.addOption(smokeProject);
    parser.addOption(smokeUv);
    parser.addOption(smokeWorkflow);
    parser.addOption(smokeWorkflowReopen);
    parser.addOption(smokeTutorial);
    parser.addOption(writeHotkeysDoc);
    parser.addOption(benchShading);
    parser.addOption(benchTextured);
    parser.addOption(benchFilters);
    parser.addOption(benchViewport);
    parser.addOption(smokeOutput);
    parser.addOption(benchRender);
    parser.addOption(benchGenerate);
    parser.addOption(benchFrames);
    parser.addOption(smokeConcurrency);
    parser.addOption(smokeQuitMidStroke);
    parser.addOption(benchStroke);
    parser.addOption(benchStrokes);
    parser.addOption(benchPaint);
    parser.addOption(benchSide);
    parser.addOption(benchPenSpeed);
    parser.addOption(benchSpacing);
    parser.addOption(benchStamp);
    parser.addOption(benchStencil);
    parser.addOption(benchScreen);
    parser.addOption(benchLayers);
    parser.addOption(benchToggles);
    parser.addOption(benchBand);
    parser.addOption(goldenBrushes);
    parser.addOption(goldenDir);
    parser.addOption(goldenWrite);
}

std::optional<ScriptedRun> readScriptedRun(const SmokeOptions& options, const RecoveryOptions& recovery,
                                           const QCommandLineParser& parser) {
    ScriptedRun run;
    run.autosaveSmoke = recovery.smoke(parser);
    run.smokeClear = parser.isSet(options.smoke);
    run.smokeRender = parser.isSet(options.smokeRender);
    run.smokeNav = parser.isSet(options.smokeNav);
    run.smokeMultires = parser.isSet(options.smokeMultires);
    run.smokeTablet = parser.isSet(options.smokeTablet);
    run.smokeRenderThread = parser.isSet(options.smokeRenderThread);
    run.smokeDirtyUpload = parser.isSet(options.smokeDirtyUpload);
    run.smokeConcurrency = parser.isSet(options.smokeConcurrency);
    run.smokeQuitMidStroke = parser.isSet(options.smokeQuitMidStroke);
    run.bench = parser.isSet(options.benchRender);
    run.benchStroke = parser.isSet(options.benchStroke);
    run.benchPaint = parser.isSet(options.benchPaint);
    run.smokeLayers = parser.isSet(options.smokeLayers);
    run.smokeFreeze = parser.isSet(options.smokeFreeze);
    run.smokeRemesh = parser.isSet(options.smokeRemesh);
    run.smokeGuides = parser.isSet(options.smokeGuides);
    run.smokeStamps = parser.isSet(options.smokeStamps);
    run.smokePbr = parser.isSet(options.smokePbr);
    run.smokePaint = parser.isSet(options.smokePaint);
    run.smokeGpuPaint = parser.isSet(options.smokeGpuPaint);
    run.smokeProject = parser.isSet(options.smokeProject);
    run.smokeUv = parser.isSet(options.smokeUv);
    run.smokeWorkflow = parser.isSet(options.smokeWorkflow);
    run.smokeWorkflowReopen = parser.isSet(options.smokeWorkflowReopen);
    run.benchLayers = parser.isSet(options.benchLayers);
    run.goldenBrushes = parser.isSet(options.goldenBrushes);
    run.smokeTutorial = parser.isSet(options.smokeTutorial);
    run.writeHotkeysDoc = parser.isSet(options.writeHotkeysDoc);
    run.smoke = run.smokeClear || run.smokeRender || run.smokeNav || run.smokeMultires || run.smokeTablet ||
                run.smokeRenderThread || run.smokeDirtyUpload || run.smokeConcurrency ||
                run.smokeQuitMidStroke || run.bench || run.benchStroke || run.goldenBrushes ||
                run.smokeLayers || run.benchLayers || run.smokeFreeze || run.smokeStamps || run.smokePbr ||
                run.smokePaint || run.benchPaint || run.smokeProject || run.smokeGpuPaint || run.smokeUv ||
                run.smokeRemesh || run.smokeGuides || run.smokeWorkflow || run.smokeWorkflowReopen ||
                run.autosaveSmoke || run.smokeTutorial || run.writeHotkeysDoc;

    if (run.bench) {
        bool triangleCountOk = true;
        bool framesOk = true;
        run.benchOptions.meshPath = parser.positionalArguments().value(0);
        if (parser.isSet(options.benchGenerate)) {
            run.benchOptions.generateTriangles =
                parser.value(options.benchGenerate).toULongLong(&triangleCountOk);
        }
        run.benchOptions.frames = parser.value(options.benchFrames).toInt(&framesOk);
        const QString shading = parser.value(options.benchShading);
        run.benchOptions.lit = shading == QStringLiteral("lit");
        run.benchOptions.flat = shading == QStringLiteral("flat");
        run.benchOptions.textured = parser.isSet(options.benchTextured);
        const QString filters = parser.value(options.benchFilters);
        run.benchOptions.ambientOcclusion =
            filters == QStringLiteral("ao") || filters == QStringLiteral("both");
        run.benchOptions.cavity = filters == QStringLiteral("cavity") || filters == QStringLiteral("both");
        bool viewportOk = true;
        if (parser.isSet(options.benchViewport)) {
            const QStringList size = parser.value(options.benchViewport).split(QLatin1Char('x'));
            bool widthOk = false;
            bool heightOk = false;
            run.benchOptions.viewport =
                size.size() == 2 ? QSize(size[0].toInt(&widthOk), size[1].toInt(&heightOk)) : QSize();
            viewportOk = widthOk && heightOk && run.benchOptions.viewport.width() >= 16 &&
                         run.benchOptions.viewport.height() >= 16;
        }
        if (!triangleCountOk || !framesOk || !viewportOk || run.benchOptions.frames < 1 ||
            (run.benchOptions.meshPath.isEmpty() == (run.benchOptions.generateTriangles == 0)) ||
            (!run.benchOptions.lit && !run.benchOptions.flat && shading != QStringLiteral("matcap")) ||
            (filters != QStringLiteral("none") && !run.benchOptions.ambientOcclusion &&
             !run.benchOptions.cavity) ||
            (run.benchOptions.textured && run.benchOptions.generateTriangles == 0)) {
            std::fputs("cumadh --bench-render: give either a mesh file or --bench-generate <triangles>, "
                       "--bench-frames >= 1, --bench-shading matcap, lit or flat, --bench-filters none, ao, "
                       "cavity or both, --bench-viewport <width>x<height>, and --bench-textured only with "
                       "--bench-generate\n",
                       stderr);
            return std::nullopt;
        }
    }

    if (run.benchStroke) {
        bool facesOk = true;
        bool strokesOk = true;
        run.strokeOptions.minimumFaces = parser.value(options.benchStroke).toULongLong(&facesOk);
        run.strokeOptions.strokes = parser.value(options.benchStrokes).toInt(&strokesOk);
        run.strokeOptions.stamp = parser.value(options.benchStamp);
        run.strokeOptions.stencil = parser.value(options.benchStencil);
        run.strokeOptions.screen = parser.value(options.benchScreen);
        if (!facesOk || !strokesOk || run.strokeOptions.minimumFaces == 0 || run.strokeOptions.strokes < 1) {
            std::fputs("cumadh --bench-stroke: give the level's face count (> 0) and --bench-strokes >= 1\n",
                       stderr);
            return std::nullopt;
        }
    }
    if (run.benchPaint) {
        bool facesOk = true;
        bool strokesOk = true;
        bool sideOk = true;
        run.paintOptions.faces = parser.value(options.benchPaint).toULongLong(&facesOk);
        run.paintOptions.strokes = parser.value(options.benchStrokes).toInt(&strokesOk);
        run.paintOptions.side = parser.value(options.benchSide).toInt(&sideOk);
        bool speedOk = true;
        bool spacingOk = true;
        run.paintOptions.pixelsPerSample = parser.value(options.benchPenSpeed).toFloat(&speedOk);
        run.paintOptions.spacing = parser.value(options.benchSpacing).toFloat(&spacingOk);
        run.paintOptions.screen = parser.value(options.benchScreen);
        sideOk = sideOk && speedOk && spacingOk && run.paintOptions.pixelsPerSample > 0.0f &&
                 run.paintOptions.spacing >= 0.0f;
        if (!facesOk || !strokesOk || !sideOk || run.paintOptions.faces == 0 ||
            run.paintOptions.strokes < 1 || !paint::TiledTexture::validSide(run.paintOptions.side)) {
            std::fputs("cumadh --bench-paint: give the plane's quad count (> 0), --bench-strokes >= 1 and "
                       "--bench-side a power of two from 512 to 8192\n",
                       stderr);
            return std::nullopt;
        }
    }
    if (run.benchLayers) {
        bool facesOk = true;
        bool togglesOk = true;
        bool bandOk = true;
        run.layerOptions.minimumFaces = parser.value(options.benchLayers).toULongLong(&facesOk);
        run.layerOptions.toggles = parser.value(options.benchToggles).toInt(&togglesOk);
        run.layerOptions.band = parser.value(options.benchBand).toFloat(&bandOk) / 100.0f;
        if (!facesOk || !togglesOk || !bandOk || run.layerOptions.minimumFaces == 0 ||
            run.layerOptions.toggles < 1 ||
            !(run.layerOptions.band > 0.0f && run.layerOptions.band <= 1.0f)) {
            std::fputs("cumadh --bench-layers: give the level's face count (> 0), --bench-toggles >= 1 and "
                       "--bench-band in (0, 100]\n",
                       stderr);
            return std::nullopt;
        }
    }
    if (run.smokeWorkflow && !parser.isSet(options.smokeOutput)) {
        std::fputs("cumadh --smoke-workflow: give --smoke-output <dir>, the folder to save the project in\n",
                   stderr);
        return std::nullopt;
    }
    if (run.smokeWorkflowReopen &&
        !parser.positionalArguments().value(0).endsWith(QStringLiteral(".cumadh"), Qt::CaseInsensitive)) {
        std::fputs("cumadh --smoke-workflow-reopen: give the .cumadh file saved by --smoke-workflow\n",
                   stderr);
        return std::nullopt;
    }
    if (run.goldenBrushes && !parser.isSet(options.goldenDir)) {
        std::fputs("cumadh --golden-brushes: give --golden-dir <tests/golden>\n", stderr);
        return std::nullopt;
    }

    run.meshPath = run.smokeRender        ? parser.value(options.smokeRender)
                   : run.smokeNav         ? parser.value(options.smokeNav)
                   : run.smokeMultires    ? parser.value(options.smokeMultires)
                   : run.smokeDirtyUpload ? parser.value(options.smokeDirtyUpload)
                   : run.smokeWorkflow    ? parser.value(options.smokeWorkflow)
                   : run.bench || run.benchStroke || run.goldenBrushes || run.smokeConcurrency ||
                           run.smokeQuitMidStroke || run.smokeLayers || run.benchLayers || run.smokeFreeze ||
                           run.smokeStamps || run.smokePbr || run.smokePaint || run.benchPaint ||
                           run.smokeProject || run.smokeGpuPaint || run.smokeUv || run.smokeRemesh ||
                           run.smokeGuides || run.smokeTutorial || run.autosaveSmoke
                       ? QString() // the benchmarks and these tests make their own
                       : parser.positionalArguments().value(0);
    return run;
}

} // namespace cumadh::app
