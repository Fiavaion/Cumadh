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
// (render/renderer.h). What an object shows is its active subdivision level. The
// render thread reads level meshes only inside upload jobs, holding a shared pointer
// to the level it uploads, so deleting a level never pulls a mesh from under it. A
// scene's object list never changes once it is shown (a new scene replaces the old
// one entirely); visibility flags change on the UI thread and reach the render thread
// as a copy in FrameState. An object's levels change only through the level commands
// (level_controller.h), which switch the active level with showLevel() once its mesh
// is on the GPU, and write level positions only after finishRenderJobs().
//
// Sculpting (ADR-009) does not re-upload: the mesh's writer moves vertices through
// MultiresMesh::setPositions, which marks the BVH leaves owning them dirty, and turns
// the dirty leaves into a patch (their vertices and recomputed normals) that the render
// thread applies before its next frame. The stroke worker (ADR-011) hands its patches
// to patchSink() from its own thread; the UI thread uses markDirty().
//
// The mesh lock (ARCHITECTURE §7, ADR-011): while a stroke or an undo runs on another
// thread, that thread is the shown meshes' writer and holds the mesh lock while it writes.
// UI-thread code that reads positions or BVHs of shown levels in the meantime (picking
// the tumble pivot, framing) takes the lock first, with a short timeout, and skips its
// work if it cannot get it; a starting render thread takes it while it uploads the
// meshes. Workers share ownership of the lock (sharedMeshLock()) and of the scene
// (sharedScene(), or an aliasing pointer to one object's mesh, sharedMesh()), so
// neither can be freed under them whatever is destroyed first.

#include "app/viewport/render_thread.h"
#include "core/math/bounds.h"
#include "core/scene/camera.h"
#include "core/scene/camera_bookmarks.h"
#include "render/renderer.h"

#include <QPointF>
#include <QString>
#include <QWindow>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace cumadh {
class MultiresMesh;
struct Scene;
struct VertexPatch;
} // namespace cumadh

namespace cumadh::platform {
class ViewportSurface;
} // namespace cumadh::platform

namespace cumadh::app {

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
    // The same, for the level commands (level_controller.h), the only code that
    // changes an object's levels (see the rules above), and for workers that must keep
    // it alive.
    std::shared_ptr<Scene> sharedScene() const { return m_scene; }
    // Object `index`'s mesh, sharing ownership of the whole scene (for the stroke
    // worker); null if there is no such object.
    std::shared_ptr<MultiresMesh> sharedMesh(std::size_t index) const;

    // Shows subdivision level `level` of object `index` (MUDBOX_PARITY §7, §8 Page
    // Up/Down): uploads that level's mesh on the render thread without waiting, then,
    // back on the UI thread, makes it the object's active level, emits
    // objectLevelChanged() and calls `done` with an empty string. The level must be
    // current (MultiresMesh::isCurrent). On failure, or if the scene was replaced
    // meanwhile, nothing changes and `done` gets the reason (user-readable).
    void showLevel(std::size_t index, std::size_t level, std::function<void(const QString& error)> done);
    // The vertices of BVH `leaves` of object `object`'s level `level` moved (the leaves
    // LevelBvh::takeDirtyLeaves() returns after MultiresMesh::setPositions): copies them
    // and their neighbours' vertices, with recomputed normals, into a patch
    // (core/bvh/vertex_patch.h) and queues it for the render thread, which applies
    // every patch queued before the next frame in one batch, then draws it. Nothing
    // happens if the level is not the one shown. Call it from the mesh's writer (the
    // UI thread in this slice; the stroke worker next).
    void markDirty(std::size_t object, std::size_t level, std::span<const uint32_t> leaves);
    // Queues an already built patch of object `object` (markDirty's second half, for
    // the benchmark, which times the two apart) and asks for a frame.
    void postVertexPatch(std::size_t object, std::shared_ptr<const VertexPatch> patch);
    // A function any thread may call to queue a patch (RenderThread::postVertexPatch):
    // the stroke worker's sink. It stays valid after the viewport is gone (it then drops
    // patches), and follows the render thread as it is stopped and restarted.
    using PatchSink =
        std::function<void(std::size_t object, std::shared_ptr<const VertexPatch> patch, uint64_t sourceNs)>;
    PatchSink patchSink() const;
    // The same for paint texture patches (RenderThread::postTexturePatch): the paint
    // strokes' and paint layer commands' sink.
    using TexturePatchSink =
        std::function<void(std::shared_ptr<const render::TexturePatch> patch, uint64_t sourceNs)>;
    TexturePatchSink texturePatchSink() const;
    // The same for GPU paint jobs (RenderThread::postPaintJob, ADR-023); a job posted while
    // no render thread runs is dropped, which fails its readback.
    using PaintJobSink = std::function<void(std::shared_ptr<render::PaintJob> job, uint64_t sourceNs)>;
    PaintJobSink paintJobSink() const;
    // GPU milliseconds and dabs of the paint jobs run so far (benchmark; RenderThread).
    std::vector<render::PaintEngine::Timing> takePaintGpuTimes();
    uint64_t paintJobsRefused() const { return m_renderThread ? m_renderThread->paintJobsRefused() : 0; }
    // Copies a rectangle of a mip level of a paint texture's GPU image back (the paint
    // smoke): waits for the render thread. False, with `error`, if the texture is not on
    // the GPU or the renderer is not running.
    bool readLiveTexture(const std::shared_ptr<const render::LiveTexture>& texture, int level, int x, int y,
                         int width, int height, std::vector<std::byte>& out, QString* error);
    // Milliseconds each batch of patches took on the render thread (RenderThread).
    std::vector<double> takePatchUploadTimes();
    // Milliseconds from pen sample to uploaded patch, per batch (RenderThread).
    std::vector<double> takePatchLatencies();
    // Milliseconds a patch waited on the render thread, per batch (RenderThread).
    std::vector<double> takePatchQueueTimes();
    // Milliseconds from pen sample to patch handed to the render thread (RenderThread).
    std::vector<double> takePatchComputeTimes();
    // The stages of each frame that showed a pen-made patch (RenderThread).
    std::vector<FrameStages> takeFrameStages();

    // The mesh lock (see above), held by a thread other than the UI thread while it
    // writes shown meshes; shared, so a worker keeps it alive while it holds it. The UI
    // thread locks it with tryLockMeshes() before reading them.
    std::shared_ptr<std::timed_mutex> sharedMeshLock() const { return m_meshLock; }
    std::unique_lock<std::timed_mutex> tryLockMeshes() const;
    // Waits until the render thread has run every job posted so far (up to
    // RenderThread::kDefaultWait), so no upload still reads a level mesh. False if it
    // did not answer.
    bool finishRenderJobs();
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
    // Frames the selection (MUDBOX_PARITY §2, `F`). Cumadh has no selection yet, so this
    // frames the visible objects: the same view as frameAll() until M3 brings face and
    // object selection.
    void frameSelection();

    // Camera bookmarks 1..9 (MUDBOX_PARITY §2). Recalling an empty slot does nothing
    // and returns false.
    const CameraBookmarks& bookmarks() const { return m_bookmarks; }
    void storeBookmark(int slot);
    // Replaces every slot (a project being opened brings its own, or none).
    void setBookmarks(const CameraBookmarks& bookmarks);
    bool recallBookmark(int slot);

    const render::DisplayOptions& displayOptions() const { return m_displayOptions; }
    void setDisplayOptions(const render::DisplayOptions& options);

    // The brush cursor ring (render::BrushCursor): centred on `centre` with radius
    // `radius`, both in logical pixels of this window. Drawn by the render thread over
    // the next frames until hideBrushCursor().
    void showBrushCursor(QPointF centre, float radius);
    void hideBrushCursor();
    // The stencil overlay (render/stencil_overlay.h, MUDBOX_PARITY §5), its placement in
    // logical pixels of this window. Drawn by the render thread until replaced.
    void setStencilOverlay(const render::StencilOverlay& overlay);

    // The lit mode's environment maps (render/ibl.h; null: lights only) and object
    // `index`'s material (render/pbr_pass.h; null: the default), handed to the render
    // thread with the next frame, which uploads what changed (ADR-018). A new scene
    // starts every object on the default material.
    void setEnvironment(std::shared_ptr<const render::EnvironmentMaps> maps);
    const std::shared_ptr<const render::EnvironmentMaps>& environment() const { return m_environment; }
    void setMaterial(std::size_t index, std::shared_ptr<const render::MaterialBinding> material);
    // The guide curves' overlay: a line list in world space (null: none), handed to the render
    // thread with the next frame (app/guide_controller.h, ADR-026).
    void setGuideLines(std::shared_ptr<const std::vector<Vec3>> lines);
    const std::shared_ptr<const std::vector<Vec3>>& guideLines() const { return m_guideLines; }
    std::shared_ptr<const render::MaterialBinding> material(std::size_t index) const;

    int framesPresented() const { return m_framesPresented; }

    // True once the render thread has a device and renderer (until it stops).
    bool rendererRunning() const { return m_rendererRunning; }
    // The device and swapchain, as reported when the renderer started (zeroed before).
    const VkPhysicalDeviceProperties* physicalDeviceProperties() const { return &m_info.properties; }
    VkFormat colorFormat() const { return m_info.colorFormat; }
    // Whether presented frames can be copied back (readback).
    bool supportsGrab() const { return m_info.readbackSupported; }
    // The largest device-local memory heap (0 before the renderer started).
    VkDeviceSize deviceLocalBytes() const { return m_info.deviceLocalBytes; }
    // Whether the running renderer paints on the GPU (ADR-023), why not, and its budget.
    bool gpuPainting() const { return m_info.gpuPainting; }
    const std::string& gpuPaintingWhy() const { return m_info.paintWhy; }
    const render::PaintEngineInfo& paintBudget() const { return m_info.paintBudget; }
    // The swapchain's present mode ("mailbox", "fifo", ...; ADR-032), empty before it started.
    const std::string& presentMode() const { return m_info.presentMode; }
    // Smaller GPU paint limits than the device's (`cumadh --paint-gpu-budget`, tests); used by
    // the next render thread that starts.
    void setPaintBudgetOverride(render::PaintBudgetOverride budget) { m_paintBudgetOverride = budget; }
    // Test switches for frame pacing (ADR-032; `cumadh --present-mode`, `--pace-hz`): the present
    // mode the next render thread asks for, and a refresh rate to pace by instead of the
    // screen's (0: the screen's).
    void setPacingOverride(gpu::PresentPreference preference, double paceHz) {
        m_presentPreference = preference;
        m_paceHz = paceHz;
    }
    // The refresh rate frames are paced by: the override, else the window's screen's.
    double pacingRefreshHz() const;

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
    // Object `index` now shows another subdivision level (showLevel).
    void objectLevelChanged(int index);
    // The renderer could not start or stopped, or a mesh could not be uploaded
    // (user-readable).
    void renderError(const QString& message);
    // A render thread started (the first, or one after the window's surface was made
    // again): GPU state that only patches built, the paint textures, must be sent again.
    void rendererStarted();
    // The window's device pixel ratio may have changed (moved to a screen with another
    // scale, or the scale changed): what is sized in framebuffer pixels from logical ones
    // (the freeze overlay's stripes) must be sized again.
    void scaleChanged();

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

    // The surface the render thread draws to (ADR-036); made with the thread, destroyed once
    // it has been joined. Declared first so that it goes after the thread.
    std::unique_ptr<platform::ViewportSurface> m_surface;
    std::unique_ptr<RenderThread> m_renderThread;
    // Shared with patch sinks on other threads: the running render thread, or null.
    struct PatchGate {
        std::mutex mutex;
        RenderThread* thread = nullptr;
    };
    std::shared_ptr<PatchGate> m_patchGate = std::make_shared<PatchGate>();
    std::shared_ptr<std::timed_mutex> m_meshLock = std::make_shared<std::timed_mutex>();
    // Changes whenever a render thread starts or stops. Status messages carry the value
    // their thread started with, and those from an earlier thread are dropped: a
    // "started" queued just before a join must not mark the viewport as running.
    uint64_t m_threadGeneration = 0;
    std::shared_ptr<Scene> m_scene;
    Camera m_camera;
    CameraBookmarks m_bookmarks;
    render::DisplayOptions m_displayOptions;
    bool m_cursorShown = false;
    QPointF m_cursorCentre; // logical pixels
    float m_cursorRadius = 0.0f;
    render::StencilOverlay m_stencil; // logical pixels
    std::shared_ptr<const render::EnvironmentMaps> m_environment;
    std::vector<std::shared_ptr<const render::MaterialBinding>> m_materials; // per scene object
    std::shared_ptr<const std::vector<Vec3>> m_guideLines;
    RenderInfo m_info;
    render::PaintBudgetOverride m_paintBudgetOverride;
    gpu::PresentPreference m_presentPreference = gpu::PresentPreference::Auto;
    double m_paceHz = 0.0;
    bool m_rendererRunning = false;
    bool m_renderFailed = false; // do not restart a renderer that could not start
    bool m_framePending = true;  // frame the camera once the window has a size
    int m_framesPresented = 0;
};

} // namespace cumadh::app
