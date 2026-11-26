#include "app/smoke_concurrency.h"

#include "app/freeze_controller.h"
#include "app/layer_controller.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/smoke_test.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "core/undo/undo_stack.h"

#include <QAction>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QTimer>
#include <QWindow>

// QWindowSystemInterface is Qt's (semi-public, "qpa") entry point for platform input;
// flushing it delivers the synthetic input at once (as smoke_tablet.cpp does).
#include <qpa/qwindowsysteminterface.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iterator>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

// Qt Test's input injection, exported by QtGui (see smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {

// Holds the mesh lock on a thread of its own (a std::timed_mutex must be unlocked by
// the thread that locked it) until release(), or for `releaseAfter` at most, so a
// worker waiting for it is released even while the UI thread is blocked.
class MeshLockHolder {
  public:
    MeshLockHolder(std::shared_ptr<std::timed_mutex> lock, std::chrono::milliseconds releaseAfter)
        : m_lock(std::move(lock)), m_thread([this, releaseAfter] { hold(releaseAfter); }) {
        std::unique_lock guard(m_mutex);
        m_changed.wait(guard, [this] { return m_held; });
    }
    ~MeshLockHolder() {
        release();
        m_thread.join();
    }
    MeshLockHolder(const MeshLockHolder&) = delete;
    MeshLockHolder& operator=(const MeshLockHolder&) = delete;

    void release() {
        {
            const std::lock_guard guard(m_mutex);
            m_release = true;
        }
        m_changed.notify_all();
    }

  private:
    void hold(std::chrono::milliseconds releaseAfter) {
        m_lock->lock();
        std::unique_lock guard(m_mutex);
        m_held = true;
        m_changed.notify_all();
        m_changed.wait_for(guard, releaseAfter, [this] { return m_release; });
        m_lock->unlock();
    }

    std::shared_ptr<std::timed_mutex> m_lock;
    std::mutex m_mutex;
    std::condition_variable m_changed;
    bool m_held = false;
    bool m_release = false;
    std::thread m_thread; // last: starts after the members it uses
};

namespace {

using namespace std::chrono_literals;

void pump(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

bool sameBits(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0;
}

} // namespace

ConcurrencySmokeTest::ConcurrencySmokeTest(MainWindow* window, Mode mode, QString meshPath)
    : m_window(window), m_mode(mode), m_meshPath(std::move(meshPath)) {}

ConcurrencySmokeTest::~ConcurrencySmokeTest() = default;

void ConcurrencySmokeTest::start() { QTimer::singleShot(0, this, &ConcurrencySmokeTest::run); }

void ConcurrencySmokeTest::check(bool ok, const QString& what) {
    if (!ok) {
        m_failures << what;
    }
}

bool ConcurrencySmokeTest::waitFrames(int frames, int timeoutMs) {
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

bool ConcurrencySmokeTest::waitIdle(int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while ((m_window->levels()->busy() || m_window->strokes()->strokeInProgress()) &&
           timer.elapsed() < timeoutMs) {
        pump(10);
    }
    return !m_window->levels()->busy() && !m_window->strokes()->strokeInProgress();
}

void ConcurrencySmokeTest::run() {
    check(waitFrames(3, 30000), QStringLiteral("no frames at start"));
    if (m_failures.isEmpty() && load()) {
        if (m_mode == Mode::QuitMidStroke) {
            quitMidStroke();
            return;
        }
        checkRefusedDuringStroke();
        checkRefusedDuringUndo();
        checkLayerCommands();
        checkRenderRestartWaits();
    }
    finish();
}

void ConcurrencySmokeTest::finish() {
    const int validation = validationErrorCount();
    check(validation == 0, QStringLiteral("%1 Vulkan validation errors").arg(validation));
    const bool pass = m_failures.isEmpty();
    const QString message =
        (pass ? QStringLiteral("PASS; ")
              : QStringLiteral("FAIL: ") + m_failures.join(QStringLiteral("; ")) + QStringLiteral("; ")) +
        m_notes.join(QStringLiteral("; "));
    const SmokeResult result = pass              ? SmokeResult::Pass
                               : validation != 0 ? SmokeResult::ValidationErrors
                                                 : SmokeResult::BrokenPromise;
    m_holder.reset();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

// A sphere with two levels, framed, and a Sculpt brush big enough to hit it.
bool ConcurrencySmokeTest::load() {
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"sphere", makeQuadSphere(12), true});
    MultiresMesh& mesh = scene->objects.front().mesh;
    for (int k = 0; k < 2; ++k) {
        if (mesh.addLevel().status != AddLevelStatus::Added) {
            check(false, QStringLiteral("a level could not be added"));
            return false;
        }
    }
    QString error;
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->setScene(scene, &error)) {
        check(false, QStringLiteral("the scene was not shown: %1").arg(error));
        return false;
    }
    viewport->frameAll();
    m_window->strokes()->setBrush(sculpt::BrushKind::Sculpt);
    m_window->strokes()->setSize(40.0f);
    return waitFrames(2, 10000);
}

void ConcurrencySmokeTest::stroke() {
    QWindow* viewport = m_window->viewport();
    const QPointF centre(viewport->width() / 2.0, viewport->height() / 2.0);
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

// 1. While a stroke is in flight (the worker behind), nothing else may write the mesh or
// replace the scene.
void ConcurrencySmokeTest::checkRefusedDuringStroke() {
    VulkanViewport* viewport = m_window->viewport();
    LevelController* levels = m_window->levels();
    StrokeController* strokes = m_window->strokes();
    auto* import = m_window->findChild<QAction*>(QStringLiteral("file.import"));
    const std::shared_ptr<Scene> scene = viewport->sharedScene();
    const MultiresMesh& mesh = scene->objects.front().mesh;

    stroke(); // the first stroke, not held back: something to undo later
    strokes->waitForStrokes();
    check(levels->history().count() == 1, QStringLiteral("the first stroke was not recorded"));
    const std::size_t levelCount = mesh.levelCount();

    m_holder = std::make_unique<MeshLockHolder>(viewport->sharedMeshLock(), 60s);
    stroke();
    check(strokes->strokeInProgress(), QStringLiteral("the held-back stroke is not in flight"));
    check(import != nullptr && !import->isEnabled(), QStringLiteral("Import is enabled during a stroke"));
    check(!levels->canUndo(), QStringLiteral("Undo is enabled during a stroke"));
    levels->undo();
    check(!levels->busy() && levels->history().index() == 1,
          QStringLiteral("an undo started during a stroke"));
    levels->addLevel();
    check(!levels->busy() && mesh.levelCount() == levelCount,
          QStringLiteral("adding a level started during a stroke"));
    QString error;
    check(!m_window->importMeshFile(m_meshPath, &error), QStringLiteral("Import went ahead during a stroke"));
    check(viewport->sharedScene() == scene, QStringLiteral("the scene was replaced during a stroke"));
    m_notes << QStringLiteral("during a stroke: %1").arg(error);

    m_holder.reset(); // the worker catches up
    strokes->waitForStrokes();
    check(!strokes->strokeInProgress(), QStringLiteral("the stroke did not finish"));
    check(levels->history().count() == 2, QStringLiteral("the held-back stroke was not recorded"));
    check(import != nullptr && import->isEnabled(), QStringLiteral("Import stays disabled after the stroke"));
}

// 2. While an undo job runs (the command lent to the level worker), Import must not
// clear the history under it, and no stroke or level command may start.
void ConcurrencySmokeTest::checkRefusedDuringUndo() {
    VulkanViewport* viewport = m_window->viewport();
    LevelController* levels = m_window->levels();
    StrokeController* strokes = m_window->strokes();
    auto* import = m_window->findChild<QAction*>(QStringLiteral("file.import"));
    const std::shared_ptr<Scene> scene = viewport->sharedScene();
    const MultiresMesh& mesh = scene->objects.front().mesh;
    const std::size_t levelCount = mesh.levelCount();
    // The state the undo returns to: after the first stroke. Undo the second and redo
    // it to learn it (bit-exact undo is what the other tests prove).
    levels->undo();
    check(waitIdle(30000), QStringLiteral("the first undo did not finish"));
    const std::vector<Vec3> afterFirst = mesh.active().positions;
    levels->redo();
    check(waitIdle(30000), QStringLiteral("the redo did not finish"));

    m_holder = std::make_unique<MeshLockHolder>(viewport->sharedMeshLock(), 60s);
    levels->undo(); // blocks on the lock on the level worker
    check(levels->busy(), QStringLiteral("the undo job did not start"));
    check(levels->history().lent(), QStringLiteral("the undo job runs without the history's command lent"));
    check(import != nullptr && !import->isEnabled(), QStringLiteral("Import is enabled during an undo"));
    QString error;
    check(!m_window->importMeshFile(m_meshPath, &error),
          QStringLiteral("Import went ahead during an undo (it clears the history the job is using)"));
    check(viewport->sharedScene() == scene, QStringLiteral("the scene was replaced during an undo"));
    check(levels->history().count() == 2, QStringLiteral("the history changed during an undo"));
    m_notes << QStringLiteral("during an undo: %1").arg(error);
    stroke();
    check(!strokes->strokeInProgress(), QStringLiteral("a stroke started during an undo"));
    levels->addLevel();
    check(mesh.levelCount() == levelCount, QStringLiteral("a level was added during an undo"));

    m_holder.reset();
    check(waitIdle(30000), QStringLiteral("the held-back undo did not finish"));
    check(!levels->history().lent(), QStringLiteral("the history is still lent after the undo"));
    check(levels->history().index() == 1 && levels->history().count() == 2,
          QStringLiteral("the undo did not step the history back once"));
    check(sameBits(mesh.active().positions, afterFirst),
          QStringLiteral("the held-back undo did not restore the level bit for bit"));

    check(m_window->importMeshFile(m_meshPath, &error),
          QStringLiteral("Import failed when idle: %1").arg(error));
    check(levels->history().count() == 0, QStringLiteral("Import did not clear the history"));
    check(waitFrames(2, 10000), QStringLiteral("no frames after Import"));
}

// 3. Sculpt layer commands are mesh jobs like any other (ADR-011, ADR-013).
void ConcurrencySmokeTest::checkLayerCommands() {
    VulkanViewport* viewport = m_window->viewport();
    LevelController* levels = m_window->levels();
    LayerController* layers = m_window->layers();
    StrokeController* strokes = m_window->strokes();
    auto* import = m_window->findChild<QAction*>(QStringLiteral("file.import"));
    const std::shared_ptr<Scene> scene = viewport->sharedScene();
    const MultiresMesh& mesh = scene->objects.front().mesh;
    levels->addLevel(); // the imported sphere has only its base; layers need a level
    check(waitIdle(60000) && mesh.activeLevel() == 1, QStringLiteral("no level to put layers on"));
    layers->newLayer();
    check(waitIdle(30000) && mesh.layers(1).layers.size() == 1, QStringLiteral("New Layer did nothing"));
    if (mesh.layers(1).layers.empty()) {
        return;
    }
    const uint32_t id = mesh.layers(1).layers.front().id;

    // A stroke in flight (into the new layer): no layer command may start.
    m_holder = std::make_unique<MeshLockHolder>(viewport->sharedMeshLock(), 60s);
    stroke();
    check(strokes->strokeInProgress(), QStringLiteral("the held-back stroke into a layer is not in flight"));
    layers->newLayer();
    layers->setVisible(id, false);
    check(!levels->busy() && mesh.layers(1).layers.size() == 1 && mesh.layers(1).layers.front().visible,
          QStringLiteral("a layer command started during a stroke"));
    m_holder.reset();
    strokes->waitForStrokes();
    check(!mesh.layers(1).layers.front().offsets.nonZeroVertices().empty(),
          QStringLiteral("the stroke did not go into the current layer"));
    const std::size_t recorded = levels->history().count();

    // A layer command in flight: no stroke, level command or Import.
    m_holder = std::make_unique<MeshLockHolder>(viewport->sharedMeshLock(), 60s);
    layers->setVisible(id, false); // blocks on the lock on the level worker
    check(levels->busy(), QStringLiteral("the layer command did not start"));
    stroke();
    check(!strokes->strokeInProgress(), QStringLiteral("a stroke started during a layer command"));
    levels->addLevel();
    check(mesh.levelCount() == 2, QStringLiteral("a level was added during a layer command"));
    check(import != nullptr && !import->isEnabled(),
          QStringLiteral("Import is enabled during a layer command"));
    QString error;
    check(!m_window->importMeshFile(m_meshPath, &error),
          QStringLiteral("Import went ahead during a layer command"));
    check(viewport->sharedScene() == scene, QStringLiteral("the scene was replaced during a layer command"));
    checkCommandsRefusedDuringJob(id);
    m_holder.reset();
    check(waitIdle(30000), QStringLiteral("the held-back layer command did not finish"));
    check(!mesh.layers(1).layers.front().visible,
          QStringLiteral("the held-back layer command did not apply"));
    check(levels->history().count() == recorded + 1 &&
              levels->history().command(levels->history().index() - 1).label() == "Hide layer",
          QStringLiteral("the layer command is not on the history"));
}

// While a layer job runs (the worker may be changing the layer stack), every layer and
// freeze command is refused before it reads the stack: each says only that Cumadh is busy.
// Moving the only layer up or down would otherwise say "already the top/bottom layer",
// read from the stack under the job. The Layers panel's commands are disabled meanwhile.
void ConcurrencySmokeTest::checkCommandsRefusedDuringJob(uint32_t id) {
    LevelController* levels = m_window->levels();
    LayerController* layers = m_window->layers();
    FreezeController* freeze = m_window->freeze();
    QStringList said;
    const auto record = [&said](const QString& text) { said << text; };
    const QMetaObject::Connection fromLevels = QObject::connect(levels, &LevelController::message, record);
    const QMetaObject::Connection fromLayers = QObject::connect(layers, &LayerController::message, record);
    const QMetaObject::Connection fromFreeze = QObject::connect(freeze, &FreezeController::message, record);
    const std::size_t layerCount =
        m_window->viewport()->sharedScene()->objects.front().mesh.layers(1).layers.size();
    const std::function<void()> commands[] = {
        [&] { layers->newLayer(); },
        [&] { layers->duplicateLayer(); },
        [&] { layers->deleteLayer(); },
        [&] { layers->mergeDown(); },
        [&] { layers->moveUp(); },
        [&] { layers->moveDown(); },
        [&] { layers->rename(id, QStringLiteral("Renamed")); },
        [&] { layers->setLocked(id, true); },
        [&] { layers->setOpacity(id, 50); },
        [&] { layers->toggleVisible(); },
        [&] { layers->toggleLocked(); },
        [&] { freeze->invert(); },
        [&] { freeze->clear(); },
        [&] { freeze->freezeBorder(); },
    };
    for (const std::function<void()>& command : commands) {
        command();
    }
    QObject::disconnect(fromLevels);
    QObject::disconnect(fromLayers);
    QObject::disconnect(fromFreeze);
    const QString busy = said.isEmpty() ? QString() : said.front();
    check(said.size() == static_cast<qsizetype>(std::size(commands)) &&
              busy.contains(QStringLiteral("still working")) && said.count(busy) == said.size(),
          QStringLiteral("layer and freeze commands during a layer job did not all just refuse: %1")
              .arg(said.join(QStringLiteral(" | "))));
    check(m_window->viewport()->sharedScene()->objects.front().mesh.layers(1).layers.size() == layerCount,
          QStringLiteral("a layer command changed the stack during a layer job"));
    for (const char* name :
         {"layer.new", "layer.duplicate", "layer.delete", "layer.mergeDown", "layer.moveUp", "layer.moveDown",
          "layer.rename", "layer.toggleVisible", "layer.toggleLocked"}) {
        const QAction* action = m_window->findChild<QAction*>(QString::fromLatin1(name));
        check(action != nullptr && !action->isEnabled(),
              QStringLiteral("%1 is enabled during a layer job").arg(QString::fromLatin1(name)));
    }
}

// 4. A render thread that (re)starts uploads the shown meshes under the mesh lock: it
// must not draw before a writer holding the lock lets go.
void ConcurrencySmokeTest::checkRenderRestartWaits() {
    VulkanViewport* viewport = m_window->viewport();
    m_holder = std::make_unique<MeshLockHolder>(viewport->sharedMeshLock(), 60s);
    viewport->destroy(); // SurfaceAboutToBeDestroyed: the render thread is stopped
    pump(10);
    viewport->create();
    viewport->show();
    QElapsedTimer timer;
    timer.start();
    while (!viewport->isExposed() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    const int frames = viewport->framesPresented();
    timer.restart();
    while (timer.elapsed() < 800) {
        viewport->requestUpdate();
        pump(20);
    }
    check(viewport->framesPresented() == frames,
          QStringLiteral("the restarted render thread drew before the mesh lock was free (it read the "
                         "meshes while another thread could write them)"));
    m_holder.reset();
    check(waitFrames(3, 20000), QStringLiteral("no frames after the mesh lock was released"));
}

// The event loop ends right after a release while the worker is behind (it waits for
// the lock, which the holder lets go after 700 ms, whatever the UI thread is doing).
// main() then stops the background work; the check runs when the viewport, the scene's
// owner, is destroyed.
void ConcurrencySmokeTest::quitMidStroke() {
    VulkanViewport* viewport = m_window->viewport();
    StrokeController* strokes = m_window->strokes();
    LevelController* levels = m_window->levels();
    QObject::connect(viewport, &QObject::destroyed, [strokes, levels] {
        if (strokes->strokeInProgress()) {
            reportSmokeResult(SmokeResult::BrokenPromise,
                              QStringLiteral("FAIL, a stroke was still in flight when the viewport (the "
                                             "scene's owner) was destroyed"));
            std::_Exit(static_cast<int>(SmokeResult::BrokenPromise));
        }
        if (levels->history().count() != 1) {
            reportSmokeResult(SmokeResult::BrokenPromise,
                              QStringLiteral("FAIL, the stroke's undo record was lost at shutdown"));
            std::_Exit(static_cast<int>(SmokeResult::BrokenPromise));
        }
        reportSmokeResult(
            SmokeResult::Pass,
            QStringLiteral("PASS; the stroke was finished and recorded before the viewport went"));
    });
    m_holder = std::make_unique<MeshLockHolder>(viewport->sharedMeshLock(), 700ms);
    stroke();
    if (!strokes->strokeInProgress()) {
        check(false, QStringLiteral("the stroke is not in flight at the release"));
        finish();
        return;
    }
    QCoreApplication::exit(static_cast<int>(SmokeResult::Pass)); // at once, the worker still behind
}

} // namespace cumadh::app
