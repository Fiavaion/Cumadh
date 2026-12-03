#include "app/smoke_guides.h"

#include "app/golden_image.h"
#include "app/guide_controller.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/remesh_controller.h"
#include "app/remesh_dialog.h"
#include "app/stroke_controller.h"
#include "app/symmetry_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/mesh/normals.h"
#include "core/mesh/primitives.h"
#include "core/multires/guide_curves.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"
#include "core/scene/scene.h"
#include "core/undo/guide_commands.h"
#include "remesh/guide_field.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QImage>
#include <QLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

// Qt's own input entry point for synthetic mouse events (LESSON-TEST-002).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 900'000;
constexpr double kChangedAtLeast = 0.0002; // 0.02 % of pixels: a curve is a line a pixel wide
constexpr int kViewportWidth = 800;        // as the other goldens (golden_brushes.h)
constexpr int kViewportHeight = 600;
constexpr uint32_t kHeadCells = 80; // 38 400 quads, as the headless guide test (tests/remesh)
constexpr uint32_t kQuads = 10000;  // as the headless guide test (tests/remesh)
constexpr uint32_t kLoopPoints = 96;
constexpr std::size_t kMouth = 2;
constexpr qint64 kStrokeWaitMs = 5000;
// Whether QuadriFlow's quads can match the signed-off goldens: their std::shuffle sequence is
// MSVC's standard library's (smoke_guides.h).
#if defined(_MSVC_STL_VERSION)
constexpr bool kRemeshGoldensApply = true;
#else
constexpr bool kRemeshGoldensApply = false;
#endif

double changedFraction(const std::vector<render::Rgb8>& a, const std::vector<render::Rgb8>& b) {
    if (a.size() != b.size() || a.empty()) {
        return 1.0;
    }
    std::size_t changed = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const int d =
            std::max({std::abs(a[i].r - b[i].r), std::abs(a[i].g - b[i].g), std::abs(a[i].b - b[i].b)});
        changed += d > 4 ? 1 : 0;
    }
    return static_cast<double>(changed) / static_cast<double>(a.size());
}

double surfaceArea(const Mesh& mesh) {
    double area = 0.0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        area += 0.5 * static_cast<double>(length(polygonNormalTimesTwoArea(mesh, f)));
    }
    return area;
}

} // namespace

GuidesSmokeTest::GuidesSmokeTest(MainWindow* window, QString outputDirectory, QString goldenDirectory,
                                 bool writeGolden)
    : m_window(window), m_outputDirectory(std::move(outputDirectory)),
      m_goldenDirectory(std::move(goldenDirectory)), m_writeGolden(writeGolden) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(20);
    connect(&m_poll, &QTimer::timeout, this, &GuidesSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &GuidesSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    connect(m_window->remesh(), &RemeshController::finished, this, [this](bool ok, const QString& message) {
        m_remeshDone = true;
        m_remeshOk = ok;
        m_remeshMessage = message;
    });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
    buildRemeshSteps();
}

void GuidesSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    // The goldens' viewport size, whatever the screen's scale factor (golden_brushes.h).
    for (QDockWidget* dock : m_window->findChildren<QDockWidget*>()) {
        dock->hide();
    }
    m_window->layout()->activate();
    QWidget* container = m_window->centralWidget();
    m_window->resize(m_window->size() + QSize(kViewportWidth, kViewportHeight) - container->size());
    m_window->activateWindow();
    m_window->viewport()->requestActivate();
    m_window->viewport()->requestUpdate();
}

bool GuidesSmokeTest::load() {
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"head", MultiresMesh(makeTestHead(kHeadCells)), true});
    VulkanViewport* viewport = m_window->viewport();
    QString error;
    if (!viewport->setScene(scene, &error)) {
        m_log << error;
        return false;
    }
    render::DisplayOptions options = viewport->displayOptions();
    options.wireframe = false;
    options.grid = false;
    options.groundPlane = false;
    viewport->setDisplayOptions(options);
    viewport->camera().setViewAxis(ViewAxis::Front);
    viewport->camera().projection = ProjectionMode::Orthographic;
    viewport->frameAll();
    viewport->camera().dolly(0.75f); // the face fills more of the golden frames
    viewport->notifyCameraChanged();
    return true;
}

QString GuidesSmokeTest::idle() const {
    // Synthetic input is delivered through the event loop: a stroke sent counts as busy until
    // the worker has finished it (or, refused, for a few seconds).
    if (m_window->strokes()->totals().strokes < m_strokesSent && m_sinceStroke.elapsed() < kStrokeWaitMs) {
        return QStringLiteral("wait");
    }
    return m_window->levels()->busy() || m_window->remesh()->busy() ||
                   m_window->strokes()->strokeInProgress() || m_window->viewport()->scene() == nullptr
               ? QStringLiteral("wait")
               : QString();
}

// Unknown (the meshes locked by a worker past tryLockMeshes's wait) reads as no count any
// step expects, so the step fails rather than passes on a guess.
std::size_t GuidesSmokeTest::curveCount() const {
    return m_window->guides()->curveCount(0).value_or(std::numeric_limits<std::size_t>::max());
}

std::vector<QPointF> GuidesSmokeTest::loopPixels(std::size_t loop) const {
    const VulkanViewport* viewport = m_window->viewport();
    const PixelProjection project(viewport->camera(), Vec2{static_cast<float>(viewport->width()),
                                                           static_cast<float>(viewport->height())});
    std::vector<QPointF> pixels;
    const std::vector<std::vector<Vec3>> loops = testHeadLoops(kLoopPoints); // kept: the loop is read from it
    for (const Vec3& p : loops[loop]) {
        if (const std::optional<Vec2> pixel = project(p)) {
            pixels.emplace_back(pixel->x, pixel->y);
        }
    }
    return pixels;
}

void GuidesSmokeTest::stroke(const std::vector<QPointF>& pixels, Qt::KeyboardModifiers modifiers) {
    VulkanViewport* viewport = m_window->viewport();
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const bool first = i == 0;
        const bool last = i + 1 == pixels.size();
        const QEvent::Type type = first  ? QEvent::MouseButtonPress
                                  : last ? QEvent::MouseButtonRelease
                                         : QEvent::MouseMove;
        qt_handleMouseEvent(viewport, pixels[i], viewport->mapToGlobal(pixels[i]),
                            last ? Qt::NoButton : Qt::LeftButton,
                            first || last ? Qt::LeftButton : Qt::NoButton, type, modifiers, m_timestamp);
        m_timestamp += 5;
    }
    viewport->hideBrushCursor(); // the ring would differ between frames
    ++m_strokesSent;
    m_sinceStroke.start();
}

double GuidesSmokeTest::alignment() const {
    const Mesh& base = m_window->viewport()->scene()->objects.front().mesh.base();
    const float band = 0.5f * static_cast<float>(std::sqrt(surfaceArea(base) / kQuads));
    const std::vector<std::vector<Vec3>> loops = testHeadLoops(128);
    return remesh::measureGuideAlignment(base, remesh::GuideField(loops, 2.0f * band), band).meanDegrees;
}

void GuidesSmokeTest::showLoops() {
    auto lines = std::make_shared<std::vector<Vec3>>();
    for (const std::vector<Vec3>& loop : testHeadLoops(128)) {
        for (std::size_t i = 1; i < loop.size(); ++i) {
            lines->push_back(loop[i - 1] + normalize(loop[i - 1]) * 0.004f);
            lines->push_back(loop[i] + normalize(loop[i]) * 0.004f);
        }
    }
    m_window->viewport()->setGuideLines(std::move(lines));
}

void GuidesSmokeTest::buildSteps() {
    LevelController* levels = m_window->levels();
    const auto topCommand = [levels]() -> std::string {
        const UndoStack& history = levels->history();
        return history.index() == 0 ? std::string() : history.command(history.index() - 1).label();
    };
    const auto drawAction = [this]() -> QAction* {
        return m_window->findChild<QAction*>(QStringLiteral("guides.draw"));
    };
    // Mirror World X: a loop round the right eye comes with its image round the left one.
    m_steps.push_back(
        {QStringLiteral("mirrored"),
         [this, drawAction] {
             m_window->symmetry()->setChoice(SymmetryController::Choice::WorldX);
             if (QAction* draw = drawAction()) {
                 draw->setChecked(true); // the menu command
             }
             stroke(loopPixels(0), Qt::NoModifier);
         },
         [this, topCommand] {
             if (const QString busy = idle(); !busy.isEmpty()) {
                 return busy;
             }
             if (!m_window->guides()->drawMode()) {
                 return QStringLiteral("Draw Guide Curves did not turn the draw mode on");
             }
             if (curveCount() != 2 || topCommand() != kDrawGuideCurveLabel) {
                 return QStringLiteral("%1 curves after a mirrored stroke, '%2' on the history")
                     .arg(curveCount())
                     .arg(QString::fromStdString(topCommand()));
             }
             // The image lies round the left eye: within a hundredth of the loop there.
             const SceneObject& object = m_window->viewport()->scene()->objects.front();
             const std::vector<Vec3> left = testHeadLoops(256)[1];
             double worst = 0.0;
             for (const SurfaceAnchor& anchor : object.guides.curves[1].points) {
                 const Vec3 p = evaluateAnchor(object.mesh, object.mesh.activeLevel(), anchor)->position;
                 float best = 1e9f;
                 for (const Vec3& q : left) {
                     best = std::min(best, length(p - q));
                 }
                 worst = std::max(worst, static_cast<double>(best));
             }
             m_log << QStringLiteral("mirrored curve within %1 of the left eye's loop").arg(worst, 0, 'f', 4);
             return worst < 0.02 ? QString() : QStringLiteral("the mirrored curve is %1 off").arg(worst);
         },
         true});
    m_steps.push_back({QStringLiteral("undo-mirrored"), [levels] { levels->undo(); },
                       [this] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return curveCount() == 0 ? QString() : QStringLiteral("Undo left the curves");
                       },
                       true});
    // Mirror off: loops round both eyes and the mouth, three strokes.
    m_steps.push_back({QStringLiteral("draw"),
                       [this] {
                           m_window->symmetry()->setChoice(SymmetryController::Choice::Off);
                           for (std::size_t loop = 0; loop < 3; ++loop) {
                               stroke(loopPixels(loop), Qt::NoModifier);
                           }
                       },
                       [this, topCommand] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           const auto& lines = m_window->viewport()->guideLines();
                           if (curveCount() != 3 || topCommand() != kDrawGuideCurveLabel || !lines ||
                               lines->size() < 200) {
                               return QStringLiteral("%1 curves, %2 overlay points")
                                   .arg(curveCount())
                                   .arg(lines ? lines->size() : 0);
                           }
                           return QString();
                       },
                       true});
    // Ctrl erases: a stroke across the mouth's loop takes it off; undo puts it back.
    m_steps.push_back(
        {QStringLiteral("erase"),
         [this] {
             const std::vector<QPointF> mouth = loopPixels(kMouth);
             QPointF centre;
             for (const QPointF& p : mouth) {
                 centre += p / static_cast<double>(mouth.size());
             }
             stroke({centre - QPointF(0, 60), centre, centre + QPointF(0, 60)}, Qt::ControlModifier);
         },
         [this, topCommand] {
             if (const QString busy = idle(); !busy.isEmpty()) {
                 return busy;
             }
             return curveCount() == 2 && topCommand() == kEraseGuideCurvesLabel
                        ? QString()
                        : QStringLiteral("%1 curves after erasing the mouth's").arg(curveCount());
         },
         true});
    m_steps.push_back({QStringLiteral("undo-erase"), [levels] { levels->undo(); },
                       [this] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return curveCount() == 3 ? QString()
                                                    : QStringLiteral("Undo did not bring the curve back");
                       },
                       true});
    // Undo takes the last curve drawn (the mouth's) off again, redo puts it back.
    m_steps.push_back({QStringLiteral("undo-draw"), [levels] { levels->undo(); },
                       [this] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return curveCount() == 2 ? QString()
                                                    : QStringLiteral("Undo did not take a curve off");
                       },
                       true});
    m_steps.push_back({QStringLiteral("redo-draw"), [levels] { levels->redo(); },
                       [this] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return curveCount() == 3 ? QString()
                                                    : QStringLiteral("Redo did not put the curve back");
                       },
                       true});
}

void GuidesSmokeTest::buildRemeshSteps() {
    LevelController* levels = m_window->levels();
    const auto mesh = [this]() -> const MultiresMesh& {
        return m_window->viewport()->scene()->objects.front().mesh;
    };
    const auto remesh = [this](bool useGuides) {
        m_window->guides()->setDrawMode(false);
        m_remeshDone = false;
        RemeshRequest request;
        request.object = 0;
        request.options.targetFaces = kQuads;
        request.options.levels = 1;
        // The signed-off goldens were remeshed with uniform density (adaptive density has been
        // on by default since the remesh rework's R4).
        request.options.adaptiveDensity = false;
        request.useGuides = useGuides;
        m_window->remesh()->run(request, false);
    };
    const auto remeshed = [this]() {
        if (!m_remeshDone || !idle().isEmpty()) {
            return QStringLiteral("wait");
        }
        m_log << m_remeshMessage;
        return m_remeshOk ? QString() : QStringLiteral("the remesh failed: %1").arg(m_remeshMessage);
    };
    // The new base in wireframe, the curves over it: the reviewer's picture.
    const auto showBase = [this, levels, mesh]() {
        if (const QString busy = idle(); !busy.isEmpty()) {
            return busy;
        }
        if (mesh().activeLevel() > 0) {
            levels->stepDown();
            return QStringLiteral("wait");
        }
        showLoops();
        return QString();
    };
    const auto setWireframe = [this](bool on) {
        render::DisplayOptions options = m_window->viewport()->displayOptions();
        options.wireframe = on;
        m_window->viewport()->setDisplayOptions(options);
    };
    const auto undoRemesh = [this, mesh]() {
        if (const QString busy = idle(); !busy.isEmpty()) {
            return busy;
        }
        const auto& lines = m_window->viewport()->guideLines();
        return mesh().base().faceCount() == 6 * kHeadCells * kHeadCells && curveCount() == 3 && lines &&
                       !lines->empty()
                   ? QString()
                   : QStringLiteral("Undo did not bring back the old base and its curves");
    };

    m_steps.push_back({QStringLiteral("remesh-unguided"), [remesh] { remesh(false); }, remeshed});
    m_steps.push_back({QStringLiteral("unguided-base"), [setWireframe] { setWireframe(true); },
                       [this, showBase] {
                           const QString shown = showBase();
                           if (shown.isEmpty()) {
                               m_unguided = alignment();
                               m_log << QStringLiteral("unguided: %1 deg").arg(m_unguided, 0, 'f', 2);
                           }
                           return shown;
                       },
                       true, QStringLiteral("guides_off"), true});
    m_steps.push_back({QStringLiteral("undo-unguided"),
                       [levels, setWireframe] {
                           setWireframe(false);
                           levels->undo();
                       },
                       undoRemesh, true});
    m_steps.push_back({QStringLiteral("remesh-guided"), [remesh] { remesh(true); }, remeshed});
    m_steps.push_back({QStringLiteral("guided-base"), [setWireframe] { setWireframe(true); },
                       [this, showBase] {
                           const QString shown = showBase();
                           if (!shown.isEmpty()) {
                               return shown;
                           }
                           const double guided = alignment();
                           m_log << QStringLiteral("guided: %1 deg").arg(guided, 0, 'f', 2);
                           return guided < 0.85 * m_unguided
                                      ? QString()
                                      : QStringLiteral(
                                            "the edges near the curves are %1 deg off them (%2 without)")
                                            .arg(guided, 0, 'f', 2)
                                            .arg(m_unguided, 0, 'f', 2);
                       },
                       true, QStringLiteral("guides_on"), true});
    m_steps.push_back({QStringLiteral("undo-guided"),
                       [levels, setWireframe] {
                           setWireframe(false);
                           levels->undo();
                       },
                       undoRemesh, true});
}

void GuidesSmokeTest::onFramePresented() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    if (!m_started) {
        if (!viewport->rendererRunning() || ++m_warmupFrames < kWarmupFrames) {
            viewport->requestUpdate();
            return;
        }
        m_started = true;
        if (!load()) {
            finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, the head could not be shown: %1")
                                                   .arg(m_log.join(QStringLiteral(", "))));
            return;
        }
        QTimer::singleShot(0, this, &GuidesSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && viewport->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &GuidesSmokeTest::captureDone);
    }
}

void GuidesSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void GuidesSmokeTest::poll() {
    const QString result = m_steps[m_step].check();
    if (result == QStringLiteral("wait")) {
        return;
    }
    m_poll.stop();
    if (!result.isEmpty()) {
        finish(SmokeResult::BrokenPromise,
               QStringLiteral("FAIL, step '%1': %2").arg(m_steps[m_step].name, result));
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    viewport->requestReadback();
    m_captureRequested = true;
    viewport->requestUpdate();
}

QString GuidesSmokeTest::checkGolden(const ReadbackImage& image, const QString& name) {
    QString error;
    const std::optional<QImage> reduced = reduceFrame(image, kGoldenWidth, kGoldenHeight, error);
    if (!reduced) {
        return error;
    }
    if (!m_outputDirectory.isEmpty()) {
        reduced->save(QDir(m_outputDirectory).filePath(name + QStringLiteral("_reduced.png")));
    }
    if (m_goldenDirectory.isEmpty()) {
        m_log << QStringLiteral("golden %1 not compared (no --golden-dir)").arg(name);
        return {};
    }
    const QString reference = QDir(m_goldenDirectory).filePath(name + QStringLiteral(".png"));
    if (m_writeGolden) {
        m_log << QStringLiteral("wrote %1").arg(reference);
        return reduced->save(reference) ? QString() : QStringLiteral("cannot write %1").arg(reference);
    }
    const QImage stored(reference);
    if (stored.isNull() || stored.size() != reduced->size()) {
        return QStringLiteral("no usable reference %1").arg(reference);
    }
    const GoldenDifference d =
        compareImages(*reduced, stored.convertToFormat(QImage::Format_RGB888), kGoldenPixelTolerance, 3);
    m_log << QStringLiteral("golden %1: mean difference %2, %3 % of pixels over %4")
                 .arg(name)
                 .arg(d.mean, 0, 'f', 3)
                 .arg(d.outliers * 100.0, 0, 'f', 3)
                 .arg(kGoldenPixelTolerance);
    if (d.mean > kGoldenMeanTolerance || d.outliers > kGoldenOutlierFraction) {
        return QStringLiteral("the frame differs from %1: mean %2 (at most %3), %4 % of pixels over %5")
            .arg(reference)
            .arg(d.mean, 0, 'f', 3)
            .arg(kGoldenMeanTolerance)
            .arg(d.outliers * 100.0, 0, 'f', 3)
            .arg(kGoldenPixelTolerance);
    }
    return {};
}

void GuidesSmokeTest::captureDone() {
    const Step& step = m_steps[m_step];
    const ReadbackImage image = m_window->viewport()->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }
    const double changed = changedFraction(image.pixels, m_previous);
    if (step.pictureChanges && changed < kChangedAtLeast) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': the picture did not change (%2 %)")
                                             .arg(step.name)
                                             .arg(changed * 100.0, 0, 'f', 2));
        return;
    }
    if (!m_outputDirectory.isEmpty()) {
        frameImage(image).save(
            QDir(m_outputDirectory)
                .filePath(
                    QStringLiteral("guides_%1_%2.png").arg(m_step, 2, 10, QLatin1Char('0')).arg(step.name)));
    }
    if (!step.golden.isEmpty() && step.remeshed && !kRemeshGoldensApply) {
        m_log << QStringLiteral("golden %1 not compared (remeshed frames: MSVC builds only; the alignment "
                                "check judges this step)")
                     .arg(step.golden);
    } else if (!step.golden.isEmpty()) {
        if (const QString wrong = checkGolden(image, step.golden); !wrong.isEmpty()) {
            finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': %2").arg(step.name, wrong));
            return;
        }
    }
    if (validationErrorCount() > 0) {
        finish(SmokeResult::ValidationErrors,
               QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                   .arg(validationErrorCount()));
        return;
    }
    m_previous = image.pixels;
    if (++m_step < m_steps.size()) {
        runStep();
        return;
    }
    finish(SmokeResult::Pass, QStringLiteral("PASS, %1 guide curve steps: %2")
                                  .arg(m_steps.size())
                                  .arg(m_log.join(QStringLiteral(", "))));
}

void GuidesSmokeTest::finish(SmokeResult result, const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_poll.stop();
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
