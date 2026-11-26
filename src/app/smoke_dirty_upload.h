#pragma once

// `cumadh --smoke-dirty-upload <mesh>`: partial GPU updates of a sculpted level (PRD M2
// "partial GPU buffer updates", ARCHITECTURE §6, ADR-009), in the real viewport.
//
// The mesh is subdivided to level 3 and shown without grid or ground. Then, twice
// (shaded, then with the wireframe on): a dab raises the surface under a point near
// the view's centre, found with the BVH (raycast, gather) and recorded on the undo
// history like every mesh edit; the dirty leaves go to
// VulkanViewport::markDirty, whose patch the render thread copies into the vertex
// buffers before the next frame, which is read back; then the whole level is uploaded
// again (showLevel) and that frame is read back too. The patch must be applied within
// kFramesForPatch presented frames of the dab, driven by its own frame request alone.
// The two frames must be identical, pixel for pixel, and differ from the frame before
// the dab. The patch must have covered only part of the level. Fails on any Vulkan
// validation error.

#include "app/smoke_test.h"
#include "render/renderer.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <chrono>
#include <cstddef>
#include <functional>
#include <vector>

namespace cumadh::app {

class MainWindow;

class DirtyUploadSmokeTest final : public QObject {
    Q_OBJECT

  public:
    explicit DirtyUploadSmokeTest(MainWindow* window);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    struct Step {
        QString name;
        std::function<void()> act;
        // Empty once the step's work is done and right, "wait" to keep waiting,
        // anything else fails. The frame after that is read back.
        std::function<QString()> check;
    };

    void buildSteps();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    QString dab(float height);
    QString compare(const QString& partial, const QString& full, const QString& before);
    void finish(SmokeResult result, const QString& message);

    MainWindow* m_window;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    int m_framesSeen = 0;  // framePresented signals since the start
    int m_framesAtDab = 0; // m_framesSeen when the last dab's patch was posted
    std::chrono::steady_clock::time_point m_dabAt;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    std::vector<std::pair<QString, std::vector<render::Rgb8>>> m_frames; // by step name
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cumadh::app
