#pragma once

// The 3D viewport: a QVulkanWindow embedded in the main window with
// QWidget::createWindowContainer. Qt owns the Vulkan device and swapchain; drawing is
// done by render::Renderer through ViewportRenderer (viewport_renderer.h).
//
// The viewport owns what is shown and how: the mesh, the camera and the display
// options. Navigation edits camera() and then calls requestUpdate(); frames are drawn
// only when something asks for one, so an idle viewport costs no GPU time.

#include "core/scene/camera.h"
#include "render/renderer.h"

#include <QString>
#include <QVulkanWindow>

#include <cstdint>
#include <memory>
#include <vector>

namespace cre {
struct Mesh;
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

class ViewportRenderer;

class VulkanViewport final : public QVulkanWindow {
    Q_OBJECT

  public:
    VulkanViewport();

    QVulkanWindowRenderer* createRenderer() override;

    // Shows `mesh` and frames the camera on it. The GPU upload happens now if the
    // renderer is running, else as soon as it starts; an upload failure is returned
    // here (false + `error`) or reported through renderError() later.
    bool setMesh(std::shared_ptr<const Mesh> mesh, QString* error);
    const std::shared_ptr<const Mesh>& mesh() const { return m_mesh; }

    // The camera, for navigation. Call requestUpdate() after changing it.
    Camera& camera() { return m_camera; }
    const Camera& camera() const { return m_camera; }
    // Width / height of the drawable area (1 before the window has a size).
    float aspectRatio() const;
    // Frames everything displayed (MUDBOX_PARITY §2, `A`), keeping the view direction.
    void frameAll();

    const render::DisplayOptions& displayOptions() const { return m_displayOptions; }
    void setDisplayOptions(const render::DisplayOptions& options);

    // Called by the renderer after each frame has been submitted for presentation.
    void notifyFramePresented();
    int framesPresented() const { return m_framesPresented; }

    // Pixel readback, used by `cre --smoke`. Request it, wait for the next
    // framePresented, then take it. Taking waits for the GPU to finish that frame.
    void requestReadback();
    bool readbackRecorded() const;
    ReadbackImage takeReadback();

    // For ViewportRenderer.
    void reportRenderError(const QString& message);
    bool takeFramePending();

  signals:
    void framePresented(int totalFrames);
    // The renderer could not start, or a mesh could not be uploaded (user-readable).
    void renderError(const QString& message);

  private:
    ViewportRenderer* m_renderer = nullptr; // owned by QVulkanWindow
    std::shared_ptr<const Mesh> m_mesh;
    Camera m_camera;
    render::DisplayOptions m_displayOptions;
    bool m_framePending = true; // frame the camera once the window has a size
    int m_framesPresented = 0;
    VkPhysicalDeviceVulkan13Features m_enabledVulkan13{}; // device creation reads it
};

} // namespace cre::app
