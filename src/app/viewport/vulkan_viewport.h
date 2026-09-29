#pragma once

// The 3D viewport: a plain QWindow with a Vulkan surface, embedded in the main window
// with QWidget::createWindowContainer. Frames are drawn on a render thread
// (render_thread.h, ADR-006); this class lives on the UI thread and never calls Vulkan
// itself beyond asking Qt for the window's surface.
//
// The viewport owns what is shown and how: the scene (its objects and their
// visibility), the camera and the display options. Navigation edits camera() and then
// calls notifyCameraChanged(), which hands a copy to the render thread; frames are
// drawn only when something asks for one, so an idle viewport costs no GPU time.
//
// Each scene object is uploaded as its own buffer set and drawn with its own draw call
// (render/renderer.h). The render thread reads the objects' meshes through shared
// pointers into the scene, so a scene's object list and meshes never change once it is
// shown; only the visibility flags do, on the UI thread, and they reach the render
// thread as a copy in FrameState. A new scene replaces the old one entirely.

#include "app/viewport/render_thread.h"
#include "core/math/bounds.h"
#include "core/scene/camera.h"
#include "core/scene/camera_bookmarks.h"
#include "render/renderer.h"

#include <QString>
#include <QWindow>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace cre {
struct Scene;
}

namespace cre::app {

// A presented frame copied back to the CPU, decoded to RGB whatever the swapchain's
// channel order was (B8G8R8A8 or R8G8B8A8).
struct ReadbackImage {
    int width = 0;
    int height = 0;
    std::vector<render::Rgb8> pixels; // row-major, top row first
    QString error;                    // set instead of pixels if the readback failed

    render::Rgb8 at(int x, int y) const { return pixels[static_cast<std::size_t>(y) * width + x]; }
};

class VulkanViewport final : public QWindow {
    Q_OBJECT

  public:
    VulkanViewport();
    ~VulkanViewport() override;

    // Shows `scene` instead of the current one and frames the camera on it. If the
    // renderer runs, this first waits for the render thread to upload every object
    // (the old buffers are freed first); `scene` becomes scene() only once that has
    // worked. On failure (no GPU or CPU memory, or a render thread that does not
    // answer) it returns false with `error`, and scene() is what is still drawn: null
    // if the old buffers were freed, else the previous scene. Without a renderer the
    // upload happens when it starts and a failure is reported through renderError().
    // Null shows nothing. Emits sceneChanged() either way.
    bool setScene(std::shared_ptr<Scene> scene, QString* error);
    // The scene shown, or null. Change visibility through setObjectVisible() only.
    const Scene* scene() const { return m_scene.get(); }
    // Shows or hides object `index` (MUDBOX_PARITY §11 Object List visibility) and
    // emits objectVisibilityChanged(). The camera does not move. Out-of-range: no-op.
    void setObjectVisible(std::size_t index, bool visible);
    // Bounds of the visible objects (empty if none), what frameAll() fits in the view.
    Aabb visibleBounds() const;

    // The camera, for navigation. Call notifyCameraChanged() after changing it.
    Camera& camera() { return m_camera; }
    const Camera& camera() const { return m_camera; }
    // Emits cameraChanged() and schedules a frame.
    void notifyCameraChanged();
    // Width / height of the drawable area (1 before the window has a size).
    float aspectRatio() const;
    // Frames every visible object (MUDBOX_PARITY §2, `A`), keeping the view direction.
    void frameAll();
    // Frames the selection (MUDBOX_PARITY §2, `F`). Cré has no selection yet, so this
    // frames the visible objects: the same view as frameAll() until M3 brings face and
    // object selection.
    void frameSelection();

    // Camera bookmarks 1..9 (MUDBOX_PARITY §2). Recalling an empty slot does nothing
    // and returns false.
    const CameraBookmarks& bookmarks() const { return m_bookmarks; }
    void storeBookmark(int slot);
    bool recallBookmark(int slot);

    const render::DisplayOptions& displayOptions() const { return m_displayOptions; }
    void setDisplayOptions(const render::DisplayOptions& options);

    int framesPresented() const { return m_framesPresented; }

    // True once the render thread has a device and renderer (until it stops).
    bool rendererRunning() const { return m_rendererRunning; }
    // The device and swapchain, as reported when the renderer started (zeroed before).
    const VkPhysicalDeviceProperties* physicalDeviceProperties() const { return &m_info.properties; }
    VkFormat colorFormat() const { return m_info.colorFormat; }
    // Whether presented frames can be copied back (readback).
    bool supportsGrab() const { return m_info.readbackSupported; }

    // Pixel readback, used by the smoke tests. Request it, wait for framePresented
    // until readbackRecorded(), then take it.
    void requestReadback();
    bool readbackRecorded() const;
    ReadbackImage takeReadback();

    // Runs `job` on the render thread without waiting; `done` then runs on the UI
    // thread (unless the viewport is gone by then).
    void postToRenderThread(RenderThread::Job job, std::function<void()> done);
    // GPU timestamps around every frame, for the benchmark (render_thread.h).
    bool setFrameTiming(bool on);
    std::vector<double> takeGpuFrameTimes();

  signals:
    void framePresented(int totalFrames);
    void cameraChanged();
    void bookmarksChanged();
    // The scene was replaced (setScene): the object list is new.
    void sceneChanged();
    void objectVisibilityChanged(int index);
    // The renderer could not start or stopped, or a mesh could not be uploaded
    // (user-readable).
    void renderError(const QString& message);

  protected:
    bool event(QEvent* event) override;
    void exposeEvent(QExposeEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

  private:
    FrameState frameState() const;
    // Hands the current state to the render thread and asks for a frame.
    void scheduleFrame();
    void startRendering();
    void stopRendering();
    // What setScene() uploads with a running renderer: empty on success, else the
    // user-readable error. `buffersFreed` tells whether the old meshes are gone.
    QString uploadScene(const std::shared_ptr<Scene>& scene, bool& buffersFreed);
    void onRenderFailure(RenderFailure failure, const QString& detail);
    void frameIfPending();

    std::unique_ptr<RenderThread> m_renderThread;
    // Changes whenever a render thread starts or stops. Status messages carry the value
    // their thread started with, and those from an earlier thread are dropped: a
    // "started" queued just before a join must not mark the viewport as running.
    uint64_t m_threadGeneration = 0;
    std::shared_ptr<Scene> m_scene;
    Camera m_camera;
    CameraBookmarks m_bookmarks;
    render::DisplayOptions m_displayOptions;
    RenderInfo m_info;
    bool m_rendererRunning = false;
    bool m_renderFailed = false; // do not restart a renderer that could not start
    bool m_framePending = true;  // frame the camera once the window has a size
    int m_framesPresented = 0;
};

} // namespace cre::app
