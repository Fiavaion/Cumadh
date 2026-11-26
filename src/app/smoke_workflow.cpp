#include "app/smoke_workflow.h"

#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/project_controller.h"
#include "app/smoke_test.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "core/undo/undo_stack.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>
#include <QTimer>
#include <QWindow>

// QWindowSystemInterface is Qt's (semi-public, "qpa") entry point for platform input;
// flushing it delivers the synthetic input at once (as smoke_concurrency.cpp does).
#include <qpa/qwindowsysteminterface.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

// Qt Test's input injection, exported by QtGui (see smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {

namespace {

constexpr int kLevelsAdded = 2;
constexpr int kStrokes = 3;
// The process must be gone this long after the window was closed (ctest's TIMEOUT is the
// outer bound; this one names the step).
constexpr int kQuitTimeoutMs = 60'000;

void pump(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

// 64-bit FNV-1a over raw bytes.
uint64_t fnv1a(const void* data, std::size_t bytes, uint64_t hash = 14695981039346656037ull) {
    const auto* p = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < bytes; ++i) {
        hash ^= p[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

uint64_t hashOf(const std::vector<Vec3>& values) {
    return fnv1a(values.data(), values.size() * sizeof(Vec3));
}

QString hex(uint64_t value) { return QStringLiteral("%1").arg(value, 16, 16, QLatin1Char('0')); }

QString fingerprintPath(const QString& project) { return project + QStringLiteral(".fingerprint"); }

bool samePath(const QString& a, const QString& b) {
    return QFileInfo(a).canonicalFilePath() == QFileInfo(b).canonicalFilePath();
}

} // namespace

QStringList meshFingerprint(const MultiresMesh& mesh) {
    QStringList lines;
    lines << QStringLiteral("levels %1").arg(mesh.levelCount());
    for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
        const MultiresLevel& level = mesh.levelData(k);
        lines << QStringLiteral("level %1 vertices %2 faces %3 positions %4 detail %5")
                     .arg(k)
                     .arg(level.mesh->vertexCount())
                     .arg(level.mesh->faceCount())
                     .arg(hex(hashOf(level.mesh->positions)), hex(hashOf(level.detail)));
    }
    lines << QStringLiteral("active %1").arg(mesh.activeLevel());
    return lines;
}

QString WorkflowSmokeTest::projectFileName() { return QStringLiteral("workflow.cumadh"); }

WorkflowSmokeTest::WorkflowSmokeTest(MainWindow* window, Mode mode, QString path)
    : m_window(window), m_mode(mode), m_path(std::move(path)) {
    // Connected before the event loop runs: main() starts the reopen's open before this
    // object exists, but its result arrives from the job through the loop.
    connect(window->project(), &ProjectController::saved, this, [this](bool ok, const QString& text) {
        m_saved = ok ? 1 : 0;
        m_lastMessage = text;
    });
    connect(window->project(), &ProjectController::opened, this, [this](bool ok, const QString& text) {
        m_opened = ok ? 1 : 0;
        m_lastMessage = text;
    });
}

void WorkflowSmokeTest::start() { QTimer::singleShot(0, this, &WorkflowSmokeTest::run); }

void WorkflowSmokeTest::check(bool ok, const QString& what) {
    if (!ok) {
        m_failures << what;
    }
}

bool WorkflowSmokeTest::waitFrames(int frames, int timeoutMs) {
    VulkanViewport* viewport = m_window->viewport();
    const int target = viewport->framesPresented() + frames;
    QElapsedTimer timer;
    timer.start();
    while (viewport->framesPresented() < target && timer.elapsed() < timeoutMs) {
        viewport->requestUpdate();
        pump(5);
    }
    return viewport->framesPresented() >= target;
}

bool WorkflowSmokeTest::waitIdle(int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    const auto idle = [this] {
        return !m_window->levels()->busy() && !m_window->strokes()->strokeInProgress() &&
               !m_window->project()->busy();
    };
    while (!idle() && timer.elapsed() < timeoutMs) {
        pump(10);
    }
    return idle();
}

void WorkflowSmokeTest::run() {
    check(waitFrames(3, 30000), QStringLiteral("no frames at start"));
    if (m_failures.isEmpty()) {
        const bool done = m_mode == Mode::Sculpt ? sculpt() : reopen();
        check(done, QStringLiteral("the run stopped early"));
    }
    finish();
}

void WorkflowSmokeTest::stroke(double row) {
    QWindow* viewport = m_window->viewport();
    const QPointF centre(viewport->width() / 2.0, viewport->height() / 2.0 + row);
    const auto send = [&](QPointF at, Qt::MouseButtons state, Qt::MouseButton changed, QEvent::Type type) {
        qt_handleMouseEvent(viewport, at, viewport->mapToGlobal(at), state, changed, type, Qt::NoModifier,
                            m_timestamp);
        QWindowSystemInterface::flushWindowSystemEvents();
        m_timestamp += 5;
    };
    const QPointF from = centre - QPointF(60.0, 0.0);
    const QPointF to = centre + QPointF(60.0, 10.0);
    send(from, Qt::NoButton, Qt::NoButton, QEvent::MouseMove);
    send(from, Qt::LeftButton, Qt::LeftButton, QEvent::MouseButtonPress);
    constexpr int kSteps = 12;
    for (int i = 1; i <= kSteps; ++i) {
        send(from + (to - from) * (static_cast<double>(i) / kSteps), Qt::LeftButton, Qt::NoButton,
             QEvent::MouseMove);
    }
    send(to, Qt::NoButton, Qt::LeftButton, QEvent::MouseButtonRelease);
}

// Process 1: the mesh main() imported, subdivided, sculpted, saved and fingerprinted.
bool WorkflowSmokeTest::sculpt() {
    VulkanViewport* viewport = m_window->viewport();
    LevelController* levels = m_window->levels();
    StrokeController* strokes = m_window->strokes();
    ProjectController* project = m_window->project();
    const std::shared_ptr<Scene> scene = viewport->sharedScene();
    if (scene == nullptr || scene->objects.size() != 1) {
        check(false, QStringLiteral("the import did not give one object"));
        return false;
    }
    const MultiresMesh& mesh = scene->objects.front().mesh;
    m_notes << QStringLiteral("imported %1 vertices").arg(mesh.base().vertexCount());

    // A stale file from an earlier run must not stand in for this one's.
    const QString file = QDir(m_path).filePath(projectFileName());
    QFile::remove(file);
    QFile::remove(fingerprintPath(file));
    check(QDir().mkpath(m_path), QStringLiteral("cannot make the folder %1").arg(m_path));

    // Shift+D, as the user presses it: the action the hotkey triggers.
    auto* addLevel = m_window->findChild<QAction*>(QStringLiteral("mesh.addLevel"));
    if (addLevel == nullptr) {
        check(false, QStringLiteral("no mesh.addLevel action"));
        return false;
    }
    for (int i = 0; i < kLevelsAdded; ++i) {
        addLevel->trigger();
        check(waitIdle(120000), QStringLiteral("adding level %1 did not finish").arg(i + 1));
    }
    if (mesh.levelCount() != kLevelsAdded + 1 || mesh.activeLevel() != kLevelsAdded) {
        check(false, QStringLiteral("after Shift+D x%1: %2 levels, level %3 shown")
                         .arg(kLevelsAdded)
                         .arg(mesh.levelCount())
                         .arg(mesh.activeLevel()));
        return false;
    }
    m_notes << QStringLiteral("level %1: %2 vertices").arg(kLevelsAdded).arg(mesh.active().vertexCount());

    viewport->frameAll();
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    strokes->setSize(40.0f);
    check(waitFrames(2, 10000), QStringLiteral("no frames after framing"));
    const std::vector<Vec3> before = mesh.active().positions;
    const std::size_t recorded = levels->history().count();
    for (int i = 0; i < kStrokes; ++i) {
        stroke(30.0 * (i - 1));
        strokes->waitForStrokes();
    }
    check(waitIdle(30000), QStringLiteral("the strokes did not finish"));
    check(levels->history().count() == recorded + kStrokes,
          QStringLiteral("%1 strokes went on the history, not %2")
              .arg(levels->history().count() - recorded)
              .arg(kStrokes));
    const std::vector<Vec3>& after = mesh.active().positions;
    std::size_t moved = 0;
    for (std::size_t v = 0; v < before.size() && v < after.size(); ++v) {
        moved += std::memcmp(&before[v], &after[v], sizeof(Vec3)) != 0 ? 1 : 0;
    }
    check(moved > 0, QStringLiteral("the strokes moved no vertex"));
    m_notes << QStringLiteral("%1 vertices moved").arg(moved);
    if (!m_failures.isEmpty()) {
        return false;
    }

    project->saveTo(file);
    QElapsedTimer timer;
    timer.start();
    while (m_saved < 0 && timer.elapsed() < 120000) {
        pump(10);
    }
    if (m_saved != 1) {
        check(false, m_saved < 0 ? QStringLiteral("the save did not finish")
                                 : QStringLiteral("the save failed: %1").arg(m_lastMessage));
        return false;
    }
    check(!project->isModified(), QStringLiteral("still modified after saving"));
    check(samePath(project->currentPath(), file), QStringLiteral("the saved file is not the project's path"));

    QFile out(fingerprintPath(file));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        check(false, QStringLiteral("cannot write %1").arg(out.fileName()));
        return false;
    }
    QTextStream(&out) << meshFingerprint(mesh).join(QLatin1Char('\n')) << '\n';
    m_notes << QStringLiteral("saved %1 (%2 bytes)").arg(file).arg(QFileInfo(file).size());
    return true;
}

// Process 2: the .cumadh main() opened from the command line, compared with the fingerprint.
bool WorkflowSmokeTest::reopen() {
    ProjectController* project = m_window->project();
    QElapsedTimer timer;
    timer.start();
    while (m_opened < 0 && project->busy() && timer.elapsed() < 120000) {
        pump(10);
    }
    check(waitIdle(30000), QStringLiteral("the open did not finish"));
    if (m_opened == 0) {
        check(false, QStringLiteral("the open failed: %1").arg(m_lastMessage));
        return false;
    }
    if (!samePath(project->currentPath(), m_path)) {
        check(false, QStringLiteral("the project's path is '%1', not the file given on the command line")
                         .arg(project->currentPath()));
        return false;
    }
    const std::shared_ptr<Scene> scene = m_window->viewport()->sharedScene();
    if (scene == nullptr || scene->objects.size() != 1) {
        check(false, QStringLiteral("the opened scene does not have one object"));
        return false;
    }
    QFile in(fingerprintPath(m_path));
    if (!in.open(QIODevice::ReadOnly | QIODevice::Text)) {
        check(false, QStringLiteral("cannot read %1 (run --smoke-workflow first)").arg(in.fileName()));
        return false;
    }
    const QStringList saved = QString::fromUtf8(in.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const QStringList opened = meshFingerprint(scene->objects.front().mesh);
    if (saved != opened) {
        for (qsizetype i = 0; i < std::max(saved.size(), opened.size()); ++i) {
            if (saved.value(i) != opened.value(i)) {
                check(false,
                      QStringLiteral("the opened mesh differs from the saved one: saved '%1', opened '%2'")
                          .arg(saved.value(i), opened.value(i)));
                break;
            }
        }
        return false;
    }
    check(!project->isModified(), QStringLiteral("modified right after opening"));
    check(m_window->levels()->history().count() == 0,
          QStringLiteral("the history is not empty after opening"));
    check(waitFrames(3, 10000), QStringLiteral("no frames after opening"));
    m_notes << saved.value(0) << saved.value(saved.size() - 2);
    return m_failures.isEmpty();
}

void WorkflowSmokeTest::finish() {
    const int validation = validationErrorCount();
    check(validation == 0, QStringLiteral("%1 Vulkan validation errors").arg(validation));
    if (m_failures.isEmpty()) {
        // The user's quit: closing the main window ends the event loop (the last window),
        // after closeEvent has stopped the background work. Nothing is unsaved, so it asks
        // nothing; if it did, the window would stay and the timer below fails the run.
        QTimer::singleShot(kQuitTimeoutMs, [] {
            reportSmokeResult(SmokeResult::Timeout, QStringLiteral("FAIL, the process did not quit"));
            QCoreApplication::exit(static_cast<int>(SmokeResult::Timeout));
        });
        if (m_window->close()) {
            reportSmokeResult(SmokeResult::Pass, QStringLiteral("PASS; ") +
                                                     m_notes.join(QStringLiteral("; ")) +
                                                     QStringLiteral("; the window closed"));
            return;
        }
        m_failures << QStringLiteral("closing the window was refused");
    }
    const SmokeResult result = validation != 0 ? SmokeResult::ValidationErrors : SmokeResult::BrokenPromise;
    reportSmokeResult(result, QStringLiteral("FAIL: ") + (m_failures + m_notes).join(QStringLiteral("; ")));
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
