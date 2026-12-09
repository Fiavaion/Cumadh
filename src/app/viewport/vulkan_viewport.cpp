#include "app/viewport/vulkan_viewport.h"

#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/mesh/mesh.h"
#include "core/scene/navigation.h"
#include "core/scene/scene.h"
#include "platform/viewport_surface.h"

#include <QExposeEvent>
#include <QPlatformSurfaceEvent>
#include <QResizeEvent>
#include <QScreen>
#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <cmath>
#include <exception>
#include <new>
#include <string>
#include <utility>

namespace cumadh::app {
namespace {

constexpr float kDegrees = 3.14159265359f / 180.0f;

// The mesh each object shows, its active level, with that level's BVH (the vertex
// order of its buffers). Both are shared, so a render-thread job keeps what it uploads
// alive even if the level is deleted.
std::vector<MeshUpload> meshesOf(const std::shared_ptr<Scene>& scene) {
    std::vector<MeshUpload> meshes;
    if (scene) {
        for (const SceneObject& object : scene->objects) {
            const std::size_t level = object.mesh.activeLevel();
            meshes.push_back({object.mesh.sharedLevel(level), object.mesh.sharedBvh(level)});
        }
    }
    return meshes;
}

} // namespace

VulkanViewport::VulkanViewport() {
    setSurfaceType(QSurface::VulkanSurface);
    // The default view looks at the model from the front right, slightly from above.
    m_camera.yaw = 30.0f * kDegrees;
    m_camera.pitch = -15.0f * kDegrees;
    connect(this, &QWindow::screenChanged, this, &VulkanViewport::scaleChanged);
    // The render thread paces by the screen's refresh rate (ADR-032): hand over the new one
    // now, not with the next frame request.
    connect(this, &QWindow::screenChanged, this, [this] {
        if (m_renderThread) {
            m_renderThread->setState(frameState(), false);
        }
    });
}

VulkanViewport::~VulkanViewport() { stopRendering(); }

bool VulkanViewport::event(QEvent* event) {
    switch (event->type()) {
    case QEvent::UpdateRequest: scheduleFrame(); return true;
    case QEvent::DevicePixelRatioChange:
        if (m_surface) {
            m_surface->windowChanged();
        }
        emit scaleChanged();
        break;
    case QEvent::PlatformSurface:
        // The swapchain must go before the surface Qt is about to destroy.
        if (static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() ==
            QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            stopRendering();
        }
        break;
    default: break;
    }
    return QWindow::event(event);
}

void VulkanViewport::exposeEvent(QExposeEvent*) {
    if (isExposed()) {
        startRendering();
        frameIfPending();
        scheduleFrame();
    } else if (m_renderThread) {
        m_renderThread->setState(frameState(), false); // hidden or minimised: stop drawing
    }
}

void VulkanViewport::resizeEvent(QResizeEvent*) {
    if (m_surface) {
        m_surface->windowChanged(); // before the frame below picks up the new size
    }
    frameIfPending();
    scheduleFrame();
}

double VulkanViewport::pacingRefreshHz() const {
    if (m_paceHz > 0.0) {
        return m_paceHz;
    }
    return screen() != nullptr ? screen()->refreshRate() : 0.0;
}

FrameState VulkanViewport::frameState() const {
    FrameState state;
    state.camera = m_camera;
    state.options = m_displayOptions;
    const double scale = devicePixelRatio();
    state.pixelSize = {static_cast<uint32_t>(std::lround(width() * scale)),
                       static_cast<uint32_t>(std::lround(height() * scale))};
    state.exposed = isExposed();
    state.refreshHz = pacingRefreshHz();
    state.cursor.visible = m_cursorShown;
    state.cursor.x = static_cast<float>(m_cursorCentre.x() * scale);
    state.cursor.y = static_cast<float>(m_cursorCentre.y() * scale);
    state.cursor.radius = static_cast<float>(m_cursorRadius * scale);
    state.cursor.scale = static_cast<float>(scale);
    state.stencil = m_stencil; // to physical pixels: positions scale up, per-pixel rates down
    for (int i = 0; i < 2; ++i) {
        state.stencil.centre[i] = static_cast<float>(m_stencil.centre[i] * scale);
        state.stencil.axisU[i] = static_cast<float>(m_stencil.axisU[i] / scale);
        state.stencil.axisV[i] = static_cast<float>(m_stencil.axisV[i] / scale);
    }
    if (m_scene) {
        for (const SceneObject& object : m_scene->objects) {
            state.visible.push_back(object.visible);
        }
    }
    state.environment = m_environment;
    state.materials = m_materials;
    state.guideLines = m_guideLines;
    return state;
}

void VulkanViewport::showBrushCursor(QPointF centre, float radius) {
    if (m_cursorShown && centre == m_cursorCentre && radius == m_cursorRadius) {
        return;
    }
    m_cursorShown = true;
    m_cursorCentre = centre;
    m_cursorRadius = radius;
    scheduleFrame();
}

void VulkanViewport::setStencilOverlay(const render::StencilOverlay& overlay) {
    if (!(overlay == m_stencil)) {
        m_stencil = overlay;
        scheduleFrame();
    }
}

void VulkanViewport::setGuideLines(std::shared_ptr<const std::vector<Vec3>> lines) {
    m_guideLines = std::move(lines);
    scheduleFrame();
}

void VulkanViewport::setEnvironment(std::shared_ptr<const render::EnvironmentMaps> maps) {
    m_environment = std::move(maps);
    scheduleFrame();
}

void VulkanViewport::setMaterial(std::size_t index, std::shared_ptr<const render::MaterialBinding> material) {
    if (!m_scene || index >= m_scene->objects.size()) {
        return;
    }
    m_materials.resize(m_scene->objects.size());
    m_materials[index] = std::move(material);
    scheduleFrame();
}

std::shared_ptr<const render::MaterialBinding> VulkanViewport::material(std::size_t index) const {
    return index < m_materials.size() ? m_materials[index] : nullptr;
}

void VulkanViewport::hideBrushCursor() {
    if (m_cursorShown) {
        m_cursorShown = false;
        scheduleFrame();
    }
}

void VulkanViewport::scheduleFrame() {
    if (m_renderThread) {
        m_renderThread->setState(frameState(), true);
    }
}

void VulkanViewport::startRendering() {
    QVulkanInstance* instance = vulkanInstance();
    if (m_renderThread || m_renderFailed || instance == nullptr) {
        return;
    }
    m_surface = std::make_unique<platform::ViewportSurface>(*this);
    const VkSurfaceKHR surface = m_surface->surface();
    if (surface == VK_NULL_HANDLE) {
        m_surface.reset();
        onRenderFailure(RenderFailure::Start, QStringLiteral("no Vulkan surface for the window"));
        return;
    }
    RenderThread::Setup setup;
    setup.getInstanceProcAddr =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(instance->getInstanceProcAddr("vkGetInstanceProcAddr"));
    setup.instance = instance->vkInstance();
    setup.surface = surface;
    setup.meshes = meshesOf(m_scene);
    setup.meshLock = m_meshLock; // a stroke or an undo may be writing them (ADR-011)
    setup.state = frameState();
    setup.paintBudget = m_paintBudgetOverride;
    setup.presentPreference = m_presentPreference;

    // The callbacks run on the render thread: forward each to the UI thread. The
    // thread is joined (or, if it hangs, disarmed) before this object goes, and Qt
    // drops queued calls to a deleted object. A message from a thread that has since
    // been stopped is dropped (m_threadGeneration).
    const uint64_t generation = ++m_threadGeneration;
    RenderThread::Callbacks callbacks;
    callbacks.started = [this, generation](const RenderInfo& info) {
        QMetaObject::invokeMethod(
            this,
            [this, generation, info] {
                if (generation == m_threadGeneration) {
                    m_info = info;
                    m_rendererRunning = true;
                    emit rendererStarted();
                }
            },
            Qt::QueuedConnection);
    };
    callbacks.framePresented = [this, generation] {
        QMetaObject::invokeMethod(
            this,
            [this, generation] {
                if (generation != m_threadGeneration) {
                    return;
                }
                vulkanInstance()->presentQueued(this); // Qt's hook after a present (Wayland)
                ++m_framesPresented;
                emit framePresented(m_framesPresented);
            },
            Qt::QueuedConnection);
    };
    callbacks.failed = [this, generation](RenderFailure failure, const std::string& detail) {
        QMetaObject::invokeMethod(
            this,
            [this, generation, failure, text = QString::fromStdString(detail)] {
                if (generation == m_threadGeneration) {
                    onRenderFailure(failure, text);
                }
            },
            Qt::QueuedConnection);
    };
    m_renderThread = std::make_unique<RenderThread>(std::move(setup), std::move(callbacks));
    const std::lock_guard gate(m_patchGate->mutex);
    m_patchGate->thread = m_renderThread.get();
}

void VulkanViewport::stopRendering() {
    ++m_threadGeneration; // messages the old thread has queued are now stale
    m_rendererRunning = false;
    if (!m_renderThread) {
        return;
    }
    {
        const std::lock_guard gate(m_patchGate->mutex);
        m_patchGate->thread = nullptr;
    }
    if (m_renderThread->stop()) {
        m_renderThread.reset(); // joined: the GPU is idle and the swapchain is gone
        m_surface.reset();
        return;
    }
    // The thread is stuck in the driver and has been detached. It still uses the
    // RenderThread object, so that is leaked on purpose, with its device (ADR-006
    // "Bounded waits"). Do not start another on this window.
    static_cast<void>(m_renderThread.release());
    static_cast<void>(m_surface.release()); // its swapchain may still be in use
    m_renderFailed = true;
}

void VulkanViewport::onRenderFailure(RenderFailure failure, const QString& detail) {
    switch (failure) {
    case RenderFailure::Start:
        m_renderFailed = true;
        m_rendererRunning = false;
        emit renderError(tr("The 3D viewport could not start: %1").arg(detail));
        return;
    case RenderFailure::Upload:
        emit renderError(tr("The mesh could not be displayed: %1").arg(detail));
        return;
    case RenderFailure::Memory:
        m_renderFailed = true;
        m_rendererRunning = false;
        emit renderError(tr("The 3D viewport ran out of GPU memory for its render targets."));
        return;
    case RenderFailure::Lost:
        m_renderFailed = true;
        m_rendererRunning = false;
        emit renderError(tr("The 3D viewport stopped: %1").arg(detail));
        return;
    }
}

bool VulkanViewport::setScene(std::shared_ptr<Scene> scene, QString* error) {
    // Transactional: the panel, framing and picking never see a scene that is not drawn.
    QString failure;
    bool buffersFreed = false;
    if (m_renderThread) {
        failure = uploadScene(scene, buffersFreed);
    }
    if (failure.isEmpty()) {
        m_scene = std::move(scene);
        m_materials.clear(); // the new objects start on the default material
    } else {
        spdlog::error("{}", failure.toStdString());
        if (buffersFreed) {
            m_scene.reset(); // the previous scene is no longer on the GPU either
        }
        if (error != nullptr) {
            *error = failure;
        }
    }
    m_framePending = true;
    emit sceneChanged();
    frameIfPending();
    scheduleFrame();
    return failure.isEmpty();
}

QString VulkanViewport::uploadScene(const std::shared_ptr<Scene>& scene, bool& buffersFreed) {
    buffersFreed = false;
    bool uploaded = true;
    std::string uploadError;
    try {
        const std::vector<MeshUpload> shown = meshesOf(scene);
        // One job for every object: the old buffers are freed, then each object gets
        // its own. Waits for it; an exception from it is rethrown here.
        const bool answered = m_renderThread->call([&](RenderContext* context) {
            if (context == nullptr) {
                return; // no renderer: nothing to upload to
            }
            buffersFreed = true;
            std::vector<render::MeshSource> meshes;
            for (const MeshUpload& mesh : shown) {
                meshes.push_back({mesh.mesh.get(), mesh.order.get()});
            }
            uploaded = context->renderer.setMeshes(meshes, uploadError);
        });
        if (!answered) {
            return tr("The mesh could not be displayed: the 3D viewport is not responding.");
        }
    } catch (const std::bad_alloc&) {
        // Display needs triangulated copies of the mesh; a huge one can exhaust memory.
        return tr("There is not enough memory to display the mesh.");
    } catch (const std::exception& e) {
        return tr("The mesh could not be displayed: %1").arg(QString::fromUtf8(e.what()));
    }
    if (!uploaded) {
        return tr("The mesh could not be displayed: %1").arg(QString::fromStdString(uploadError));
    }
    return {};
}

void VulkanViewport::showLevel(std::size_t index, std::size_t level,
                               std::function<void(const QString& error)> done) {
    if (!m_scene || index >= m_scene->objects.size() || level >= m_scene->objects[index].mesh.levelCount()) {
        done(tr("There is no such subdivision level."));
        return;
    }
    // Filled in by the job on the render thread, read in `finished` on this one.
    struct Upload {
        bool ok = true;
        std::string error;
    };
    auto upload = std::make_shared<Upload>();
    const std::shared_ptr<Scene> scene = m_scene;
    // The level's BVH is its vertex order on the GPU (LevelController prepares it on a
    // worker; built here only if something skipped that).
    MultiresMesh& multires = scene->objects[index].mesh;
    if (multires.levelBvh(level) == nullptr) {
        multires.prepareLevel(level);
    }
    MeshUpload shown{multires.sharedLevel(level), multires.sharedBvh(level)};
    auto job = [index, shown = std::move(shown), upload](RenderContext* context) {
        if (context == nullptr) {
            return; // no renderer: the next one uploads the active level when it starts
        }
        try {
            upload->ok =
                context->renderer.replaceMesh(index, {shown.mesh.get(), shown.order.get()}, upload->error);
        } catch (const std::bad_alloc&) {
            upload->ok = false;
            upload->error = "there is not enough memory";
        } catch (const std::exception& e) {
            upload->ok = false;
            upload->error = e.what();
        }
    };
    auto finished = [this, scene, index, level, upload, done = std::move(done)] {
        if (scene != m_scene) {
            done(tr("The scene was replaced before the level could be shown."));
            return;
        }
        if (!upload->ok) {
            done(tr("The level could not be displayed: %1").arg(QString::fromStdString(upload->error)));
            return;
        }
        scene->objects[index].mesh.setActiveLevel(level); // current, so nothing is re-smoothed here
        emit objectLevelChanged(static_cast<int>(index));
        scheduleFrame();
        done(QString());
    };
    postToRenderThread(std::move(job), std::move(finished));
}

void VulkanViewport::markDirty(std::size_t object, std::size_t level, std::span<const uint32_t> leaves) {
    if (!m_scene || object >= m_scene->objects.size() || leaves.empty()) {
        return;
    }
    const MultiresMesh& mesh = m_scene->objects[object].mesh;
    const LevelBvh* bvh = mesh.levelBvh(level);
    if (level != mesh.activeLevel() || bvh == nullptr) {
        return; // not shown: it is uploaded whole when it is
    }
    postVertexPatch(object,
                    std::make_shared<const VertexPatch>(makeVertexPatch(mesh.level(level), *bvh, leaves)));
}

void VulkanViewport::postVertexPatch(std::size_t object, std::shared_ptr<const VertexPatch> patch) {
    if (m_renderThread) {
        m_renderThread->postVertexPatch(object, std::move(patch));
    }
    scheduleFrame();
}

std::vector<double> VulkanViewport::takePatchUploadTimes() {
    return m_renderThread ? m_renderThread->takePatchUploadTimes() : std::vector<double>{};
}

std::vector<double> VulkanViewport::takePatchComputeTimes() {
    return m_renderThread ? m_renderThread->takePatchComputeTimes() : std::vector<double>{};
}

std::vector<double> VulkanViewport::takePatchQueueTimes() {
    return m_renderThread ? m_renderThread->takePatchQueueTimes() : std::vector<double>{};
}

std::vector<FrameStages> VulkanViewport::takeFrameStages() {
    return m_renderThread ? m_renderThread->takeFrameStages() : std::vector<FrameStages>{};
}

std::vector<double> VulkanViewport::takePatchLatencies() {
    return m_renderThread ? m_renderThread->takePatchLatencies() : std::vector<double>{};
}

VulkanViewport::PatchSink VulkanViewport::patchSink() const {
    return [gate = m_patchGate](std::size_t object, std::shared_ptr<const VertexPatch> patch,
                                uint64_t sourceNs) {
        const std::lock_guard lock(gate->mutex); // the thread cannot be stopped meanwhile
        if (gate->thread != nullptr) {
            gate->thread->postVertexPatch(object, std::move(patch), sourceNs);
        }
    };
}

VulkanViewport::TexturePatchSink VulkanViewport::texturePatchSink() const {
    return [gate = m_patchGate](std::shared_ptr<const render::TexturePatch> patch, uint64_t sourceNs) {
        const std::lock_guard lock(gate->mutex); // the thread cannot be stopped meanwhile
        if (gate->thread != nullptr) {
            gate->thread->postTexturePatch(std::move(patch), sourceNs);
        }
    };
}

VulkanViewport::PaintJobSink VulkanViewport::paintJobSink() const {
    return [gate = m_patchGate](std::shared_ptr<render::PaintJob> job, uint64_t sourceNs) {
        const std::lock_guard lock(gate->mutex); // the thread cannot be stopped meanwhile
        if (gate->thread != nullptr) {
            gate->thread->postPaintJob(std::move(job), sourceNs);
        }
    };
}

std::vector<render::PaintEngine::Timing> VulkanViewport::takePaintGpuTimes() {
    return m_renderThread ? m_renderThread->takePaintGpuTimes() : std::vector<render::PaintEngine::Timing>{};
}

bool VulkanViewport::readLiveTexture(const std::shared_ptr<const render::LiveTexture>& texture, int level,
                                     int x, int y, int width, int height, std::vector<std::byte>& out,
                                     QString* error) {
    std::string why = "the renderer is not running";
    bool ok = false;
    if (m_renderThread && texture) {
        m_renderThread->call([&](RenderContext* context) {
            if (context != nullptr) {
                ok = context->renderer.liveTextures().read(texture.get(), level, x, y, width, height, out,
                                                           why);
            }
        });
    }
    if (!ok && error != nullptr) {
        *error = QString::fromStdString(why);
    }
    return ok;
}

std::shared_ptr<MultiresMesh> VulkanViewport::sharedMesh(std::size_t index) const {
    if (!m_scene || index >= m_scene->objects.size()) {
        return nullptr;
    }
    return std::shared_ptr<MultiresMesh>(m_scene, &m_scene->objects[index].mesh);
}

std::unique_lock<std::timed_mutex> VulkanViewport::tryLockMeshes() const {
    // Long enough for a stroke worker's batch or a small undo, short enough that the
    // UI does not stall behind a long one.
    constexpr std::chrono::milliseconds kWait{100};
    std::unique_lock<std::timed_mutex> lock(*m_meshLock, std::defer_lock);
    if (!lock.try_lock_for(kWait)) {
        spdlog::debug("The meshes are being written; the UI skipped reading them");
    }
    return lock;
}

bool VulkanViewport::finishRenderJobs() {
    return !m_renderThread || m_renderThread->call([](RenderContext*) {});
}

void VulkanViewport::setObjectVisible(std::size_t index, bool visible) {
    if (!m_scene || index >= m_scene->objects.size() || m_scene->objects[index].visible == visible) {
        return;
    }
    m_scene->objects[index].visible = visible;
    emit objectVisibilityChanged(static_cast<int>(index));
    scheduleFrame();
}

Aabb VulkanViewport::visibleBounds() const {
    Aabb bounds;
    if (m_scene) {
        for (const SceneObject& object : m_scene->objects) {
            if (object.visible) {
                for (const Vec3& p : object.mesh.active().positions) {
                    bounds.extend(p);
                }
            }
        }
    }
    return bounds;
}

float VulkanViewport::aspectRatio() const {
    if (width() <= 0 || height() <= 0) {
        return 1.0f;
    }
    return static_cast<float>(width()) / static_cast<float>(height());
}

void VulkanViewport::notifyCameraChanged() {
    emit cameraChanged();
    scheduleFrame();
}

void VulkanViewport::frameIfPending() {
    // Framing needs the final aspect ratio, known once the window has a size.
    if (m_framePending && width() > 0 && height() > 0) {
        m_framePending = false;
        frameAll();
    }
}

void VulkanViewport::frameAll() {
    const std::unique_lock<std::timed_mutex> meshes = tryLockMeshes();
    if (!meshes.owns_lock()) {
        return; // a stroke or an undo is writing them: framing waits for the next press
    }
    frameBox(m_camera, visibleBounds(), aspectRatio()); // an empty box frames the unit cube
    notifyCameraChanged();
}

void VulkanViewport::frameSelection() { frameAll(); }

void VulkanViewport::storeBookmark(int slot) {
    m_bookmarks.store(slot, m_camera);
    emit bookmarksChanged();
}

void VulkanViewport::setBookmarks(const CameraBookmarks& bookmarks) {
    m_bookmarks = bookmarks;
    emit bookmarksChanged();
}

bool VulkanViewport::recallBookmark(int slot) {
    const std::optional<Camera> stored = m_bookmarks.recall(slot);
    if (!stored) {
        return false;
    }
    m_camera = *stored;
    notifyCameraChanged();
    return true;
}

void VulkanViewport::setDisplayOptions(const render::DisplayOptions& options) {
    m_displayOptions = options;
    scheduleFrame();
}

void VulkanViewport::requestReadback() {
    if (m_renderThread) {
        m_renderThread->requestReadback();
    }
}

bool VulkanViewport::readbackRecorded() const { return m_renderThread && m_renderThread->readbackReady(); }

ReadbackImage VulkanViewport::takeReadback() {
    ReadbackImage image;
    if (!m_renderThread) {
        image.error = QStringLiteral("the viewport has no renderer yet");
        return image;
    }
    FrameReadback frame = m_renderThread->takeReadback();
    image.width = frame.width;
    image.height = frame.height;
    image.pixels = std::move(frame.pixels);
    image.error = QString::fromStdString(frame.error);
    return image;
}

void VulkanViewport::postToRenderThread(RenderThread::Job job, std::function<void()> done) {
    auto finish = [this, done = std::move(done)] {
        QMetaObject::invokeMethod(this, done, Qt::QueuedConnection);
    };
    if (!m_renderThread) {
        job(nullptr);
        finish();
        return;
    }
    m_renderThread->post([job = std::move(job), finish = std::move(finish)](RenderContext* context) {
        job(context);
        finish();
    });
}

bool VulkanViewport::setFrameTiming(bool on) {
    return m_renderThread ? m_renderThread->setFrameTiming(on) : !on;
}

std::vector<double> VulkanViewport::takeGpuFrameTimes() {
    return m_renderThread ? m_renderThread->takeGpuFrameTimes() : std::vector<double>{};
}

} // namespace cumadh::app
