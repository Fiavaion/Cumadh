#pragma once

// The 3D viewport: a QVulkanWindow that, in M0, only clears to a solid colour.
// It is embedded in the main window with QWidget::createWindowContainer.
// M1 replaces the clear-only renderer with the real renderer from render/.

#include <QString>
#include <QVulkanWindow>

#include <cstdint>
#include <vector>

namespace cre::app {

// An 8-bit colour as it appears on screen.
struct Rgb8 {
    uint8_t r;
    uint8_t g;
    uint8_t b;

    friend bool operator==(const Rgb8&, const Rgb8&) = default;
};

// The viewport background. The renderer converts it for whatever swapchain format the
// driver provides (UNORM or sRGB), so the presented pixels always hold these bytes.
inline constexpr Rgb8 kViewportClearColor{38, 44, 56}; // dark slate

// A presented frame copied back to the CPU, decoded to RGB whatever the swapchain's
// channel order was (B8G8R8A8 or R8G8B8A8).
struct ReadbackImage {
    int width = 0;
    int height = 0;
    std::vector<Rgb8> pixels; // row-major, top row first
    QString error;            // set instead of pixels if the readback failed

    Rgb8 at(int x, int y) const { return pixels[static_cast<std::size_t>(y) * width + x]; }
};

class ClearRenderer;

class VulkanViewport final : public QVulkanWindow {
    Q_OBJECT

  public:
    VulkanViewport();

    QVulkanWindowRenderer* createRenderer() override;

    // Called by the renderer after each frame has been submitted for presentation.
    void notifyFramePresented();
    int framesPresented() const { return m_framesPresented; }

    // Pixel readback, used by `cre --smoke`. Request it, wait for the next
    // framePresented, then take it. Taking waits for the GPU to finish that frame.
    void requestReadback();
    bool readbackRecorded() const;
    ReadbackImage takeReadback();

  signals:
    void framePresented(int totalFrames);

  private:
    ClearRenderer* m_renderer = nullptr; // owned by QVulkanWindow
    int m_framesPresented = 0;
};

} // namespace cre::app
