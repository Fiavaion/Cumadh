#include "app/smoke_multires.h"

#include "app/hotkeys.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/objects_dock.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/mesh/edges.h"
#include "core/multires/multires_mesh.h"
#include "core/multires/subdivision.h"
#include "core/scene/scene.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QKeySequence>
#include <QLabel>
#include <QList>
#include <QMessageBox>
#include <QWindow>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <string>
#include <utility>

// Qt Test's key injection, exported by QtGui (see smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text = QString(),
                                    bool autorepeat = false, ushort count = 1);

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 240'000;
constexpr double kChangedAtLeast = 0.005; // 0.5 % of pixels differ: "the picture changed"
constexpr double kSameAtMost = 0.001;     // at most 0.1 % differ: "the same picture"
constexpr float kBumpHeight = 0.2f;       // the level-2 edit, on the unit quad sphere
constexpr float kBumpRadius = 0.6f;
constexpr std::size_t kTopLevel = 5;
constexpr std::size_t kEditLevel = 2;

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

// Level k's offsets in their frames, recomputed from level k - 1 (not read from the
// level's stored arrays), as the core test does.
std::vector<Vec3> offsetsInFrames(const MultiresMesh& mesh, std::size_t k) {
    const Mesh& below = mesh.level(k - 1);
    const Mesh& level = mesh.level(k);
    std::vector<Vec3> smoothed(level.positions.size());
    std::string error;
    if (!smoothInto(below, below.positions, smoothed, error)) {
        return {};
    }
    const std::vector<TangentFrame> frames = computeTangentFrames(level, smoothed);
    std::vector<Vec3> offsets(level.positions.size());
    for (std::size_t v = 0; v < offsets.size(); ++v) {
        offsets[v] = frames[v].toLocal(level.positions[v] - smoothed[v]);
    }
    return offsets;
}

std::vector<uint32_t> allVertices(const Mesh& mesh) {
    std::vector<uint32_t> vertices(mesh.positions.size());
    std::iota(vertices.begin(), vertices.end(), 0u);
    return vertices;
}

} // namespace

MultiresSmokeTest::MultiresSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(50);
    connect(&m_poll, &QTimer::timeout, this, &MultiresSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this,
            &MultiresSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    connect(m_window->levels(), &LevelController::refused, this, [this] { ++m_refusals; });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
}

void MultiresSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->activateWindow();
    m_window->viewport()->requestActivate();
    m_window->viewport()->requestUpdate();
}

void MultiresSmokeTest::key(int keyCode, Qt::KeyboardModifiers modifiers) {
    if (QWindow* focus = QGuiApplication::focusWindow()) {
        qt_handleKeyEvent(focus, QEvent::KeyPress, keyCode, modifiers);
        qt_handleKeyEvent(focus, QEvent::KeyRelease, keyCode, modifiers);
        return;
    }
    // Not active: shortcuts cannot fire. Trigger the action the key is bound to.
    const QKeySequence pressed(QKeyCombination(modifiers, static_cast<Qt::Key>(keyCode)));
    for (QAction* action : m_window->hotkeys()->actions()) {
        if (action->shortcut() == pressed) {
            ++m_directTriggers;
            action->trigger();
            return;
        }
    }
    m_log << QStringLiteral("no action is bound to %1").arg(pressed.toString(QKeySequence::PortableText));
}

// "wait" while a level command runs; then empty if the object shows `active` of
// levels 0..`highest` and both indicators say so, else what is wrong.
QString MultiresSmokeTest::levelIs(std::size_t active, std::size_t highest) const {
    if (m_window->levels()->busy()) {
        return QStringLiteral("wait");
    }
    const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
    if (mesh.activeLevel() != active || mesh.highestLevel() != highest) {
        return QStringLiteral("level %1 of 0-%2 shown, expected %3 of 0-%4")
            .arg(mesh.activeLevel())
            .arg(mesh.highestLevel())
            .arg(active)
            .arg(highest);
    }
    const QString expected = QStringLiteral("level %1 of 0–%2").arg(active).arg(highest);
    const QString status = m_window->levelIndicator()->text();
    const QString panel = m_window->objectsDock()->levelLabel()->text();
    if (!status.contains(expected) || !panel.contains(expected)) {
        return QStringLiteral("the indicators say '%1' and '%2', expected '%3'").arg(status, panel, expected);
    }
    return {};
}

void MultiresSmokeTest::buildSteps() {
    VulkanViewport* viewport = m_window->viewport();
    LevelController* levels = m_window->levels();
    const auto setWireframe = [viewport](bool on) {
        render::DisplayOptions options = viewport->displayOptions();
        options.wireframe = on;
        options.grid = false;
        options.groundPlane = false;
        viewport->setDisplayOptions(options);
    };

    // The wireframe makes each level's density visible for the first steps.
    m_steps.push_back({QStringLiteral("base"), [setWireframe] { setWireframe(true); },
                       [this] { return levelIs(0, 0); }, Picture::Any, QStringLiteral("level0")});
    m_steps.push_back({QStringLiteral("shift-d-level-1"), [this] { key(Qt::Key_D, Qt::ShiftModifier); },
                       [this] { return levelIs(1, 1); }, Picture::Changes, QStringLiteral("level1")});
    m_steps.push_back({QStringLiteral("shift-d-level-2"), [this] { key(Qt::Key_D, Qt::ShiftModifier); },
                       [this] { return levelIs(2, 2); }, Picture::Changes, QStringLiteral("level2")});
    m_steps.push_back({QStringLiteral("page-down"), [this] { key(Qt::Key_PageDown, Qt::NoModifier); },
                       [this] { return levelIs(1, 2); }, Picture::Changes, QStringLiteral("level1-again")});
    m_steps.push_back({QStringLiteral("page-up"), [this] { key(Qt::Key_PageUp, Qt::NoModifier); },
                       [this] { return levelIs(2, 2); }, Picture::Changes, QStringLiteral("level2-again")});
    m_steps.push_back({QStringLiteral("page-up-at-top"), [this] { key(Qt::Key_PageUp, Qt::NoModifier); },
                       [this] { return levelIs(2, 2); }, Picture::Same});
    // Dense levels: the wireframe would cover everything, so the shading alone from here.
    for (std::size_t level = 3; level <= kTopLevel; ++level) {
        m_steps.push_back({QStringLiteral("shift-d-level-%1").arg(level),
                           [this, setWireframe, level] {
                               if (level == 3) {
                                   setWireframe(false);
                               }
                               key(Qt::Key_D, Qt::ShiftModifier);
                           },
                           [this, level] { return levelIs(level, level); }, Picture::Any});
    }
    // PRD M2 max-level guard: a budget far below the next level's estimate refuses it.
    m_steps.push_back({QStringLiteral("budget-refuses"),
                       [this, levels] {
                           levels->setBudgetOverride(MemoryBudget{1024 * 1024, 0});
                           key(Qt::Key_D, Qt::ShiftModifier);
                       },
                       [this, levels] {
                           levels->setBudgetOverride(std::nullopt);
                           if (m_refusals != 1) {
                               return QStringLiteral("Shift+D over the budget was not refused");
                           }
                           // The refusal (with the estimate) is in a window-modal box;
                           // close it so the next keys reach the main window again.
                           const QList<QMessageBox*> boxes = m_window->findChildren<QMessageBox*>();
                           if (boxes.isEmpty() || !boxes.front()->text().contains(QStringLiteral("budget"))) {
                               return QStringLiteral("the refusal was not shown with its estimate");
                           }
                           for (QMessageBox* box : boxes) {
                               box->close();
                           }
                           m_window->activateWindow();
                           m_window->viewport()->requestActivate();
                           return levelIs(kTopLevel, kTopLevel);
                       },
                       Picture::Same});

    // PRD M2 propagation. Detail at level 5 first: ripples along the normals.
    m_steps.push_back({QStringLiteral("sculpt-level-5"),
                       [levels] {
                           levels->editActiveLevel([](const MultiresMesh& mesh, std::size_t level) {
                               const Mesh& shown = mesh.level(level);
                               const std::vector<TangentFrame>& frames = mesh.levelData(level).frames;
                               LevelController::ScriptedEdit ripples{allVertices(shown), {}};
                               ripples.positions.resize(shown.positions.size());
                               for (std::size_t v = 0; v < shown.positions.size(); ++v) {
                                   const Vec3 p = shown.positions[v];
                                   ripples.positions[v] =
                                       p + frames[v].normal *
                                               (0.012f * std::sin(40.0f * p.x) * std::sin(40.0f * p.y));
                               }
                               return ripples;
                           });
                       },
                       [this] {
                           const QString level = levelIs(kTopLevel, kTopLevel);
                           if (!level.isEmpty()) {
                               return level;
                           }
                           const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
                           m_detailBefore = offsetsInFrames(mesh, kTopLevel);
                           m_smoothedBefore = mesh.levelData(kTopLevel).smoothed;
                           return QString();
                       },
                       Picture::Changes, QStringLiteral("level5-detail")});
    for (std::size_t level = kTopLevel - 1; level >= kEditLevel; --level) {
        m_steps.push_back({QStringLiteral("page-down-level-%1").arg(level),
                           [this] { key(Qt::Key_PageDown, Qt::NoModifier); },
                           [this, level] { return levelIs(level, kTopLevel); }, Picture::Any,
                           level == kEditLevel ? QStringLiteral("level2-before-edit") : QString()});
    }
    // A bump at level 2, on the right of the side facing the camera, so it shows in
    // profile against the background as well as in the shading.
    m_steps.push_back({QStringLiteral("edit-level-2"),
                       [this, levels, viewport] {
                           const Camera& camera = viewport->camera();
                           const Vec3 toEye = normalize(camera.eye() - viewport->visibleBounds().center());
                           m_bumpCentre = normalize(toEye + camera.right() * 1.5f);
                           levels->editActiveLevel([this](const MultiresMesh& mesh, std::size_t level) {
                               const Mesh& shown = mesh.level(level);
                               const std::vector<TangentFrame>& frames = mesh.levelData(level).frames;
                               LevelController::ScriptedEdit bump;
                               for (uint32_t v = 0; v < shown.positions.size(); ++v) {
                                   const float s = length(shown.positions[v] - m_bumpCentre) / kBumpRadius;
                                   if (s < 1.0f) {
                                       bump.vertices.push_back(v);
                                       bump.positions.push_back(
                                           shown.positions[v] +
                                           frames[v].normal * (kBumpHeight * (1 - s * s) * (1 - s * s)));
                                   }
                               }
                               return bump;
                           });
                       },
                       [this, levels] {
                           // TD-007: the scripted edit is on the history like a stroke.
                           const UndoStack& history = levels->history();
                           if (history.index() == 0 ||
                               history.command(history.index() - 1).label() != "sculpt") {
                               return QStringLiteral("the level-2 edit is not on the undo history");
                           }
                           return levelIs(kEditLevel, kTopLevel);
                       },
                       Picture::Changes, QStringLiteral("level2-after-edit")});
    for (std::size_t level = kEditLevel + 1; level <= kTopLevel; ++level) {
        m_steps.push_back({QStringLiteral("page-up-level-%1").arg(level),
                           [this] { key(Qt::Key_PageUp, Qt::NoModifier); },
                           [this, level] { return levelIs(level, kTopLevel); }, Picture::Any,
                           level == kTopLevel ? QStringLiteral("level5-after-level2-edit") : QString()});
    }
    // The numbers behind the picture: detail kept, bump propagated smoothly.
    m_steps.push_back(
        {QStringLiteral("propagation"), [] {},
         [this] {
             const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
             const std::vector<Vec3> detailAfter = offsetsInFrames(mesh, kTopLevel);
             const std::vector<Vec3>& smoothedAfter = mesh.levelData(kTopLevel).smoothed;
             if (detailAfter.size() != m_detailBefore.size() ||
                 smoothedAfter.size() != m_smoothedBefore.size()) {
                 return QStringLiteral("level 5 changed size");
             }
             float detailChange = 0.0f;
             float rise = 0.0f;
             float farChange = 0.0f;
             std::vector<Vec3> delta(smoothedAfter.size());
             for (std::size_t v = 0; v < delta.size(); ++v) {
                 detailChange = std::max(detailChange, length(detailAfter[v] - m_detailBefore[v]));
                 delta[v] = smoothedAfter[v] - m_smoothedBefore[v];
                 rise = std::max(rise, length(delta[v]));
                 if (length(m_smoothedBefore[v] - m_bumpCentre) > kBumpRadius + 0.5f) {
                     farChange = std::max(farChange, length(delta[v]));
                 }
             }
             float steepest = 0.0f;
             for (const Edge& edge : uniqueEdges(mesh.level(kTopLevel))) {
                 const float along = length(m_smoothedBefore[edge.v0] - m_smoothedBefore[edge.v1]);
                 steepest = std::max(steepest, length(delta[edge.v0] - delta[edge.v1]) / along);
             }
             m_log << QStringLiteral("level-5 detail change %1, rise %2 (bump %3), far change %4, steepest "
                                     "%5 per unit (bump's own 1.54 h/r = %6)")
                          .arg(detailChange)
                          .arg(rise)
                          .arg(kBumpHeight)
                          .arg(farChange)
                          .arg(steepest)
                          .arg(1.54f * kBumpHeight / kBumpRadius);
             if (detailChange > 1e-4f) {
                 return QStringLiteral("the level-5 detail changed by %1 in its frames").arg(detailChange);
             }
             if (rise < 0.5f * kBumpHeight || farChange > 1e-5f) {
                 return QStringLiteral("the level-2 edit did not reach level 5 as expected (rise %1, far %2)")
                     .arg(rise)
                     .arg(farChange);
             }
             if (steepest > 4.0f * kBumpHeight / kBumpRadius) {
                 return QStringLiteral("the propagated edit is not smooth (%1 per unit)").arg(steepest);
             }
             return QString();
         },
         Picture::Same});
    // MUDBOX_PARITY §7 / §11: delete the highest level (from it: level 4 is shown), then
    // the lower levels (level 4 becomes the base; the picture stays).
    m_steps.push_back({QStringLiteral("delete-highest"), [levels] { levels->deleteHighestLevel(); },
                       [this] { return levelIs(kTopLevel - 1, kTopLevel - 1); }, Picture::Changes});
    // M2 review F5: the history now holds the deleted level; the guard must count it. A
    // budget that fits the next level beside the levels alone, but not beside the
    // history too, refuses Shift+D.
    m_steps.push_back({QStringLiteral("budget-counts-history"),
                       [this, levels, viewport] {
                           const MultiresMesh& mesh = viewport->scene()->objects.front().mesh;
                           const MemoryEstimate next = mesh.estimateNextLevel();
                           const uint64_t levelsPeak = mesh.allocatedBytes() + mesh.indexBytes() +
                                                       next.cpuBytes + next.bvhBytes + next.transientBytes;
                           m_historyBytes = levels->history().totalBytes();
                           levels->setBudgetOverride(MemoryBudget{levelsPeak + m_historyBytes / 2, 0});
                           key(Qt::Key_D, Qt::ShiftModifier);
                       },
                       [this, levels] {
                           levels->setBudgetOverride(std::nullopt);
                           if (m_historyBytes < 1024 * 1024) {
                               return QStringLiteral("the history does not hold the deleted level");
                           }
                           if (m_refusals != 2) {
                               return QStringLiteral("Shift+D was not refused although the history's memory "
                                                     "puts it over the budget");
                           }
                           for (QMessageBox* box : m_window->findChildren<QMessageBox*>()) {
                               box->close();
                           }
                           m_window->activateWindow();
                           m_window->viewport()->requestActivate();
                           return levelIs(kTopLevel - 1, kTopLevel - 1);
                       },
                       Picture::Same});
    m_steps.push_back({QStringLiteral("delete-lower"), [levels] { levels->deleteLowerLevels(); },
                       [this] { return levelIs(0, 0); }, Picture::Same});
}

void MultiresSmokeTest::onFramePresented() {
    if (m_finished) {
        return;
    }
    if (!m_started) {
        if (++m_warmupFrames < kWarmupFrames || m_window->viewport()->scene() == nullptr) {
            m_window->viewport()->requestUpdate();
            return;
        }
        m_started = true;
        QTimer::singleShot(0, this, &MultiresSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && m_window->viewport()->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &MultiresSmokeTest::captureDone);
    }
}

void MultiresSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void MultiresSmokeTest::poll() {
    const QString result = m_steps[m_step].check();
    if (result == QStringLiteral("wait")) {
        return;
    }
    m_poll.stop();
    if (!result.isEmpty()) {
        finish(SmokeResult::WrongColour,
               QStringLiteral("FAIL, step '%1': %2").arg(m_steps[m_step].name, result));
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    viewport->requestReadback();
    m_captureRequested = true;
    viewport->requestUpdate();
}

void MultiresSmokeTest::captureDone() {
    const Step& step = m_steps[m_step];
    const ReadbackImage image = m_window->viewport()->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }
    const double changed = changedFraction(image.pixels, m_previous);
    m_log << QStringLiteral("%1 %2%").arg(step.name).arg(changed * 100.0, 0, 'f', 1);
    if (step.picture == Picture::Changes && changed < kChangedAtLeast) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': the picture did not change (%2 %)")
                                             .arg(step.name)
                                             .arg(changed * 100.0, 0, 'f', 2));
        return;
    }
    if (step.picture == Picture::Same && changed > kSameAtMost) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': the picture changed (%2 %)")
                                             .arg(step.name)
                                             .arg(changed * 100.0, 0, 'f', 2));
        return;
    }
    // Stepping back to a level shows exactly the frame it showed before.
    const auto sameAs = [this, &image](const QString& name) {
        for (const auto& [savedName, pixels] : m_saved) {
            if (savedName == name) {
                return changedFraction(image.pixels, pixels);
            }
        }
        return 1.0;
    };
    if (step.savedAs == QStringLiteral("level1-again") || step.savedAs == QStringLiteral("level2-again")) {
        const QString original = step.savedAs.left(step.savedAs.indexOf(QLatin1Char('-')));
        const double differs = sameAs(original);
        if (differs > kSameAtMost) {
            finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': %2 % differs from the first %3")
                                                 .arg(step.name)
                                                 .arg(differs * 100.0, 0, 'f', 2)
                                                 .arg(original));
            return;
        }
    }
    if (!step.savedAs.isEmpty()) {
        m_saved.emplace_back(step.savedAs, image.pixels);
        if (!m_outputDirectory.isEmpty()) {
            QImage png(image.width, image.height, QImage::Format_RGB888);
            for (int y = 0; y < image.height; ++y) {
                for (int x = 0; x < image.width; ++x) {
                    const render::Rgb8 c = image.at(x, y);
                    png.setPixel(x, y, qRgb(c.r, c.g, c.b));
                }
            }
            const QString path = QDir(m_outputDirectory)
                                     .filePath(QStringLiteral("multires_%1_%2.png")
                                                   .arg(m_step, 2, 10, QLatin1Char('0'))
                                                   .arg(step.savedAs));
            if (!png.save(path)) {
                spdlog::warn("Could not save {}", path.toStdString());
            }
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
    finish(SmokeResult::Pass,
           QStringLiteral("PASS, %1 level steps: %2; keys %3")
               .arg(m_steps.size())
               .arg(m_log.join(QStringLiteral(", ")))
               .arg(m_directTriggers == 0 ? QStringLiteral("went through the shortcut map")
                                          : QStringLiteral("triggered their actions directly (%1; the window "
                                                           "was not active)")
                                                .arg(m_directTriggers)));
}

void MultiresSmokeTest::finish(SmokeResult result, const QString& message) {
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
