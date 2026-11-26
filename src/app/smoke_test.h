#pragma once

// Scriptable checks that the Vulkan viewport really presents what it should. Each one
// shows the main window, waits for frames, copies frames back from the GPU, samples
// pixels and exits with a SmokeResult.
//
// `cumadh --smoke`: the viewport with nothing in it and every overlay off presents the
//   background colour everywhere (PRD M0).
// `cumadh --smoke-render <mesh>`: the mesh is really drawn (PRD M1). Three frames are
//   read back: (1) matcap only: the centre is covered and shaded (several tones), the
//   corners show the background; (2) wireframe on: pixels on the mesh change;
//   (3) grid and ground on: the lower corners show the ground.
// In debug builds with the validation layer, any validation error fails either check.

#include "render/renderer.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <vector>

namespace cumadh::app {

class VulkanViewport;
struct ReadbackImage;

// Process exit codes of `cumadh --smoke` and `cumadh --smoke-render`.
enum class SmokeResult : int {
    Pass = 0,
    WrongColour = 1,         // a sampled pixel does not match what should be there
    Timeout = 2,             // no frames presented in time (no usable GPU or display)
    NoVulkan = 3,            // Vulkan instance could not be created
    ReadbackUnsupported = 4, // swapchain cannot be copied back, or the copy failed
    VulkanTooOld = 5,        // device lacks Vulkan 1.3 (PRD D3), or the renderer failed to start
    ValidationErrors = 6,    // the Vulkan validation layer reported errors
    ImportFailed = 7,        // --smoke-render: the mesh file could not be read or uploaded
    WrongInput = 8,          // --smoke-tablet: recorded input differs from what was sent
    BrokenPromise = 9,       // --smoke-render-thread: the viewport broke one of its promises
};

enum class SmokeMode { Clear, Render };

class SmokeTest final : public QObject {
    Q_OBJECT

  public:
    SmokeTest(VulkanViewport* viewport, SmokeMode mode);

    // Starts waiting for frames. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    struct Phase {
        const char* name;
        render::DisplayOptions options;
    };

    void onFramePresented();
    void checkPresentedImage();
    // Each returns an empty string on success, else the failure description.
    QString checkClear(const ReadbackImage& image) const;
    QString checkMatcap(const ReadbackImage& image) const;
    QString checkWireframe(const ReadbackImage& image) const;
    QString checkGround(const ReadbackImage& image) const;
    void startPhase(std::size_t index);
    void finish(SmokeResult result, const QString& message);

    VulkanViewport* m_viewport;
    SmokeMode m_mode;
    std::vector<Phase> m_phases;
    std::size_t m_phase = 0;
    int m_framesInPhase = 0;
    bool m_readbackRequested = false;
    std::vector<render::Rgb8> m_matcapFrame; // phase 1's pixels, compared in phase 2
    QTimer m_watchdog;
    QElapsedTimer m_fpsTimer;
    int m_fpsFrames = -1; // < 0: not measuring
    QString m_passMessage;
    bool m_finished = false;
    bool m_checkScheduled = false;
};

// Prints to stdout (for CI logs) and to the log, so the verdict is visible either way.
void reportSmokeResult(SmokeResult result, const QString& message);

} // namespace cumadh::app
