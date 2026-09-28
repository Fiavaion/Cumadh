#include "app/viewport/vulkan_viewport.h"

#include "core/math/bounds.h"
#include "core/mesh/mesh.h"
#include "core/scene/navigation.h"

#include <QExposeEvent>
#include <QPlatformSurfaceEvent>
#include <QResizeEvent>
#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <cmath>
#include <string>
#include <utility>

namespace cre::app {
namespace {

constexpr float kDegrees = 3.14159265359f / 180.0f;

} // namespace

VulkanViewport::VulkanViewport() {
    setSurfaceType(QSurface::VulkanSurface);
    // The default view looks at the model from the front right, slightly from above.
    m_camera.yaw = 30.0f * kDegrees;
    m_camera.pitch = -15.0f * kDegrees;
}

VulkanViewport::~VulkanViewport() { stopRendering(); }

bool VulkanViewport::event(QEvent* event) {
    switch (event->type()) {
    case QEvent::UpdateRequest: scheduleFrame(); return true;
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
    frameIfPending();
    scheduleFrame();
}

FrameState VulkanViewport::frameState() const {
    FrameState state;
    state.camera = m_camera;
    state.options = m_displayOptions;
    const double scale = devicePixelRatio();
    state.pixelSize = {static_cast<uint32_t>(std::lround(width() * scale)),
                       static_cast<uint32_t>(std::lround(height() * scale))};
    state.exposed = isExposed();
    return state;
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
    const VkSurfaceKHR surface = QVulkanInstance::surfaceForWindow(this);
    if (surface == VK_NULL_HANDLE) {
        onRenderFailure(RenderFailure::Start, QStringLiteral("no Vulkan surface for the window"));
        return;
    }
    RenderThread::Setup setup;
    setup.getInstanceProcAddr =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(instance->getInstanceProcAddr("vkGetInstanceProcAddr"));
    setup.instance = instance->vkInstance();
    setup.surface = surface;
    setup.mesh = m_mesh;
    setup.state = frameState();

    // The callbacks run on the render thread: forward each to the UI thread. The
    // thread is joined before this object goes, and Qt drops queued calls to a
    // deleted object.
    RenderThread::Callbacks callbacks;
    callbacks.started = [this](const RenderInfo& info) {
        QMetaObject::invokeMethod(
            this,
            [this, info] {
                m_info = info;
                m_rendererRunning = true;
            },
            Qt::QueuedConnection);
    };
    callbacks.framePresented = [this] {
        QMetaObject::invokeMethod(
            this,
            [this] {
                vulkanInstance()->presentQueued(this); // Qt's hook after a present (Wayland)
                ++m_framesPresented;
                emit framePresented(m_framesPresented);
            },
            Qt::QueuedConnection);
    };
    callbacks.failed = [this](RenderFailure failure, const std::string& detail) {
        QMetaObject::invokeMethod(
            this, [this, failure, text = QString::fromStdString(detail)] { onRenderFailure(failure, text); },
            Qt::QueuedConnection);
    };
    m_renderThread = std::make_unique<RenderThread>(std::move(setup), std::move(callbacks));
}

void VulkanViewport::stopRendering() {
    m_renderThread.reset(); // joins: the GPU is idle and the swapchain is gone
    m_rendererRunning = false;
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

bool VulkanViewport::setMesh(std::shared_ptr<const Mesh> mesh, QString* error) {
    m_mesh = std::move(mesh);
    m_framePending = true;
    bool uploaded = true;
    if (m_renderThread) {
        const std::shared_ptr<const Mesh> shown = m_mesh;
        std::string uploadError;
        // Waits for the upload; std::bad_alloc from it is rethrown here.
        m_renderThread->call([&](RenderContext* context) {
            if (context == nullptr) {
                return; // no renderer: nothing to upload to
            }
            if (!shown) {
                context->renderer.clearMesh();
                return;
            }
            uploaded = context->renderer.setMesh(*shown, uploadError);
        });
        if (!uploaded && error != nullptr) {
            *error = tr("The mesh could not be displayed: %1").arg(QString::fromStdString(uploadError));
        }
    }
    if (!uploaded) {
        m_mesh.reset();
    }
    frameIfPending();
    scheduleFrame();
    return uploaded;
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
    Aabb bounds;
    if (m_mesh) {
        bounds = boundsOf(m_mesh->positions);
    }
    frameBox(m_camera, bounds, aspectRatio()); // an empty box frames the unit cube
    notifyCameraChanged();
}

void VulkanViewport::frameSelection() { frameAll(); }

void VulkanViewport::storeBookmark(int slot) {
    m_bookmarks.store(slot, m_camera);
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

void VulkanViewport::runOnRenderThread(const RenderThread::Job& job) {
    if (m_renderThread) {
        m_renderThread->call(job);
    } else {
        job(nullptr);
    }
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

} // namespace cre::app
