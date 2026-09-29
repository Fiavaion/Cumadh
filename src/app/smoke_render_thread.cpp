#include "app/smoke_render_thread.h"

#include "app/main_window.h"
#include "app/objects_dock.h"
#include "app/smoke_test.h"
#include "app/viewport/render_thread.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/mesh/primitives.h"
#include "core/scene/scene.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QListWidget>
#include <QRandomGenerator>
#include <QTimer>
#include <QVulkanInstance>
#include <QWindow>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>

namespace cre::app {
namespace {

using namespace std::chrono_literals;

void pump(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

// `count` tori of 2 * segments * segments / 2 triangles each, side by side on x.
std::shared_ptr<Scene> makeScene(int count, uint32_t segments) {
    auto scene = std::make_shared<Scene>();
    const Mesh torus = makeTorus(segments, segments / 2, 1.0f, 0.35f);
    NameAllocator names;
    for (int i = 0; i < count; ++i) {
        SceneObject object{names.allocate("torus"), torus, true};
        for (Vec3& p : object.mesh.positions) {
            p = p + Vec3{3.0f * static_cast<float>(i), 0.0f, 0.0f};
        }
        scene->objects.push_back(std::move(object));
    }
    return scene;
}

RenderThread::Setup setupFor(QWindow& window) {
    QVulkanInstance* instance = window.vulkanInstance();
    RenderThread::Setup setup;
    setup.getInstanceProcAddr =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(instance->getInstanceProcAddr("vkGetInstanceProcAddr"));
    setup.instance = instance->vkInstance();
    setup.surface = QVulkanInstance::surfaceForWindow(&window);
    setup.state.exposed = false; // this thread only runs jobs; nothing is drawn
    return setup;
}

bool waitFor(const std::atomic<bool>& flag, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!flag && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(5ms);
    }
    return flag;
}

} // namespace

void RenderThreadSmokeTest::start() { QTimer::singleShot(0, this, &RenderThreadSmokeTest::run); }

void RenderThreadSmokeTest::check(bool ok, const QString& what) {
    if (!ok) {
        m_failures << what;
    }
}

bool RenderThreadSmokeTest::waitFrames(int frames, int timeoutMs) {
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

bool RenderThreadSmokeTest::waitExposed(int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!m_window->viewport()->isExposed() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return m_window->viewport()->isExposed();
}

void RenderThreadSmokeTest::run() {
    check(waitFrames(3, 30000), QStringLiteral("no frames at start"));
    check(m_window->viewport()->rendererRunning(), QStringLiteral("the renderer is not running at start"));
    if (m_failures.isEmpty()) {
        checkStorms();
        checkFailedUpload();
        checkStaleStatus();
        checkCloseDuringUpload();
        checkBoundedWaits();
    }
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
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

// New scenes, visibility changes, resizes and minimising, interleaved.
void RenderThreadSmokeTest::checkStorms() {
    VulkanViewport* viewport = m_window->viewport();
    QRandomGenerator random(12345);
    int failedScenes = 0;
    for (int i = 0; i < 40; ++i) {
        const int objects = 1 + i % 5;
        QString error;
        failedScenes += viewport->setScene(makeScene(objects, 24), &error) ? 0 : 1;
        for (int j = 0; j < 4; ++j) {
            viewport->setObjectVisible(static_cast<std::size_t>(random.bounded(objects + 1)),
                                       random.bounded(2) == 1);
        }
        if (i % 4 == 0) {
            m_window->resize(600 + random.bounded(700), 400 + random.bounded(400));
        }
        viewport->requestUpdate();
        pump(i % 3);
    }
    for (int i = 0; i < 4; ++i) {
        m_window->showMinimized();
        pump(40);
        QString error;
        failedScenes += viewport->setScene(makeScene(2, 32), &error) ? 0 : 1;
        m_window->showNormal();
        pump(40);
    }
    m_window->resize(1280, 800);
    check(failedScenes == 0, QStringLiteral("%1 of 44 new scenes could not be shown").arg(failedScenes));
    check(waitFrames(3, 10000), QStringLiteral("no frames after the re-import, resize and minimise storm"));
}

// setScene() is transactional: a scene that could not be uploaded is not left behind for
// the panel, framing and picking.
void RenderThreadSmokeTest::checkFailedUpload() {
    VulkanViewport* viewport = m_window->viewport();
    auto scene = makeScene(2, 16);
    SceneObject broken{"broken", Mesh{}, true};
    // A face of 2^31 corners: more triangles than 32-bit indices can draw, so the upload
    // refuses it before reading any corner.
    broken.mesh.faces.push_back(Face{0, 0x8000'0000u});
    scene->objects.push_back(std::move(broken));
    int changes = 0;
    const QMetaObject::Connection counter =
        connect(viewport, &VulkanViewport::sceneChanged, this, [&changes] { ++changes; });
    QString error;
    const bool shown = viewport->setScene(std::move(scene), &error);
    disconnect(counter);
    check(!shown && !error.isEmpty(), QStringLiteral("a scene that cannot be uploaded was accepted"));
    check(viewport->scene() == nullptr,
          QStringLiteral("after a failed upload the viewport keeps the undrawn scene"));
    check(m_window->objectsDock()->list()->count() == 0,
          QStringLiteral("after a failed upload the Objects panel lists the undrawn objects"));
    check(viewport->visibleBounds().empty(),
          QStringLiteral("after a failed upload framing uses undrawn objects"));
    check(changes == 1,
          QStringLiteral("a failed upload emitted sceneChanged %1 times, not once").arg(changes));
    m_notes << QStringLiteral("failed upload reported as \"%1\"").arg(error);

    QString again;
    check(viewport->setScene(makeScene(2, 24), &again),
          QStringLiteral("no scene could be shown after a failed one"));
    check(waitFrames(3, 10000), QStringLiteral("no frames after a failed upload"));
}

// A render thread stopped just after it queued "started" must not leave the viewport
// believing a renderer runs.
void RenderThreadSmokeTest::checkStaleStatus() {
    VulkanViewport* viewport = m_window->viewport();
    viewport->destroy(); // SurfaceAboutToBeDestroyed: the render thread is stopped
    pump(10);
    viewport->create();
    viewport->show();
    check(waitExposed(10000), QStringLiteral("the viewport was not exposed again"));
    // The expose event started a thread. Let it create its device and report "started"
    // (and maybe a frame) without handling those reports here, then stop it.
    std::this_thread::sleep_for(2s);
    viewport->destroy();
    const int frames = viewport->framesPresented();
    pump(200); // delivers whatever the stopped thread queued
    check(!viewport->rendererRunning(),
          QStringLiteral("a \"started\" report from a stopped render thread marked the viewport as running"));
    check(viewport->framesPresented() == frames,
          QStringLiteral("frames reported by a stopped render thread were counted"));

    viewport->create();
    viewport->show();
    check(waitFrames(3, 20000), QStringLiteral("no frames after the viewport was recreated"));
    check(viewport->rendererRunning(),
          QStringLiteral("the renderer is not running after the viewport was recreated"));
}

// Closing while a new render thread uploads a scene of many objects returns after the
// object being uploaded, not after all of them (TD-001 has one large object).
void RenderThreadSmokeTest::checkCloseDuringUpload() {
    VulkanViewport* viewport = m_window->viewport();
    constexpr int kObjects = 12;
    QElapsedTimer timer;
    timer.start();
    QString error;
    check(viewport->setScene(makeScene(kObjects, 480), &error),
          QStringLiteral("the large scene was not shown"));
    const qint64 uploadMs = timer.elapsed(); // with the renderer running: upload only

    viewport->destroy(); // the scene stays; the next render thread uploads it as it starts
    pump(10);
    viewport->create();
    viewport->show();
    check(waitExposed(10000), QStringLiteral("the viewport was not exposed again"));
    std::this_thread::sleep_for(std::chrono::milliseconds(uploadMs / 4));
    timer.restart();
    viewport->destroy(); // must stop between two objects
    const qint64 stopMs = timer.elapsed();
    m_notes << QStringLiteral(
                   "close during a %1-object upload: stopped after %2 ms (the whole upload takes %3 ms)")
                   .arg(kObjects)
                   .arg(stopMs)
                   .arg(uploadMs);
    // Too fast to interrupt (a release build) proves nothing either way.
    if (uploadMs >= 1000) {
        check(
            stopMs < uploadMs / 2,
            QStringLiteral("closing during a %1 ms upload took %2 ms: the stop did not land between objects")
                .arg(uploadMs)
                .arg(stopMs));
    }

    check(viewport->setScene(makeScene(2, 24), &error),
          QStringLiteral("no scene after closing during an upload"));
    viewport->create();
    viewport->show();
    check(waitFrames(3, 20000), QStringLiteral("no frames after closing during an upload"));
}

// A render thread of its own, on a window of its own: call() and stop() give up on a
// thread that is busy for longer than they may wait.
void RenderThreadSmokeTest::checkBoundedWaits() {
    QWindow window;
    window.setSurfaceType(QSurface::VulkanSurface);
    window.setVulkanInstance(m_window->viewport()->vulkanInstance());
    window.resize(64, 64);
    window.create();

    // Shared with the jobs, which may run after this function has returned.
    struct Flags {
        std::atomic<bool> started{false};
        std::atomic<bool> busy{false};
        std::atomic<bool> release{false};
        std::atomic<bool> cancelledJobRan{false};
        std::atomic<bool> finished{false};
    };
    const auto flags = std::make_shared<Flags>();
    RenderThread::Callbacks callbacks;
    callbacks.started = [flags](const RenderInfo&) { flags->started = true; };
    callbacks.framePresented = [] {};
    callbacks.failed = [](RenderFailure, const std::string&) {};

    // Deliberately leaked: once stop() gives up, the detached thread still uses it.
    auto* stuck = new RenderThread(setupFor(window), callbacks);
    check(waitFor(flags->started, 20s), QStringLiteral("the second render thread did not start"));
    stuck->post([flags](RenderContext*) {
        flags->busy = true;
        while (!flags->release) {
            std::this_thread::sleep_for(5ms);
        }
    });
    check(waitFor(flags->busy, 10s), QStringLiteral("the blocking job did not start"));

    QElapsedTimer timer;
    timer.start();
    const bool answered = stuck->call([flags](RenderContext*) { flags->cancelledJobRan = true; }, 300ms);
    const qint64 callMs = timer.elapsed();
    timer.restart();
    const bool stopped = stuck->stop(300ms);
    const qint64 stopMs = timer.elapsed();
    check(!answered && callMs < 2000,
          QStringLiteral(
              "call() on a busy render thread returned %1 after %2 ms instead of giving up after 300 ms")
              .arg(answered)
              .arg(callMs));
    check(!stopped && stopMs < 2000,
          QStringLiteral(
              "stop() on a busy render thread returned %1 after %2 ms instead of giving up after 300 ms")
              .arg(stopped)
              .arg(stopMs));
    m_notes << QStringLiteral(
                   "bounded waits on a busy thread: call() gave up after %1 ms, stop() after %2 ms")
                   .arg(callMs)
                   .arg(stopMs);

    // Let it go: it finishes the blocking job, skips the cancelled one, runs this one
    // with no renderer as it shuts down, and ends (its surface must outlive it).
    stuck->post([flags](RenderContext*) { flags->finished = true; });
    flags->release = true;
    check(waitFor(flags->finished, 20s), QStringLiteral("the released render thread did not shut down"));
    std::this_thread::sleep_for(100ms);
    check(!flags->cancelledJobRan, QStringLiteral("a job that call() gave up on still ran"));

    // The same calls on a thread that is not busy answer normally.
    flags->started = false;
    std::atomic<bool> ran{false};
    RenderThread healthy(setupFor(window), callbacks);
    check(waitFor(flags->started, 20s), QStringLiteral("the third render thread did not start"));
    check(healthy.call([&ran](RenderContext* context) { ran = context != nullptr; }) && ran,
          QStringLiteral("call() on an idle render thread did not run the job with a renderer"));
    check(healthy.stop(), QStringLiteral("stop() on an idle render thread did not join it"));
}

} // namespace cre::app
