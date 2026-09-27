#pragma once

// `cre --smoke`: a scriptable check that the Vulkan viewport really presents frames
// cleared to kViewportClearColor. It shows the main window, waits for a few presented
// frames, copies the last one back from the GPU, samples pixels and exits.

#include <QObject>
#include <QTimer>

namespace cre::app {

class VulkanViewport;

// Process exit codes of `cre --smoke`.
enum class SmokeResult : int {
    Pass = 0,
    WrongColour = 1,
    Timeout = 2,             // no frames presented in time (no usable GPU or display)
    NoVulkan = 3,            // Vulkan instance could not be created
    ReadbackUnsupported = 4, // swapchain cannot be copied back, or the copy failed
    VulkanTooOld = 5,        // device supports less than Vulkan 1.3 (PRD D3)
};

class SmokeTest final : public QObject {
    Q_OBJECT

  public:
    explicit SmokeTest(VulkanViewport* viewport);

    // Starts waiting for frames. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    void onFramePresented(int totalFrames);
    void checkPresentedImage();
    void finish(SmokeResult result, const QString& message);

    VulkanViewport* m_viewport;
    QTimer m_watchdog;
    bool m_finished = false;
    bool m_checkScheduled = false;
};

// Prints to stdout (for CI logs) and to the log, so the verdict is visible either way.
void reportSmokeResult(SmokeResult result, const QString& message);

} // namespace cre::app
