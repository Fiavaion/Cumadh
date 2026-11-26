#pragma once

// `cumadh --smoke-layers [--smoke-output <dir>]`: sculpt layers in the real application
// (PRD M3 "Editing level 1 with a layer at level 5 preserves the layer's detail (visual +
// numeric test)"; MUDBOX_PARITY §7; ADR-013).
//
// A generated sphere with five levels. At level 5 a layer is added from the Layers
// panel's command and ripples are sculpted into it; hiding it must give back, pixel for
// pixel, the frame from before the layer (only the layer's BVH leaves are patched, so
// this checks the partial update is exact), showing it the rippled frame again, opacity
// 50 % a frame between. Then level 1 is edited (a bump) and level 5 shown again: the
// layer's stored offsets must be bit for bit what they were, every level-5 final must be
// the new smoothed surface plus the same layered offsets, and the bump must show under
// the ripples (frames saved with --smoke-output). Finally everything is undone from the
// Edit history and level 5 must be back to its first positions bit for bit. Fails on any
// Vulkan validation error.

#include "app/smoke_test.h"
#include "core/math/vec.h"
#include "render/renderer.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace cumadh::app {

class MainWindow;

class LayersSmokeTest final : public QObject {
    Q_OBJECT

  public:
    LayersSmokeTest(MainWindow* window, const QString& outputDirectory);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    enum class Picture { Changes, Same, Any };

    struct Step {
        QString name;
        std::function<void()> act;
        // Empty once the step's work is done and right; "wait" to keep waiting.
        std::function<QString()> check;
        Picture picture = Picture::Changes;
        QString savedAs = QString(); // keep (and save) the frame under this name
        QString sameAs = QString();  // the frame must equal this saved one
    };

    void buildSteps();
    bool load();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    void finish(SmokeResult result, const QString& message);
    // "wait" while a command runs, else empty if level `level` is shown.
    QString idleAt(std::size_t level) const;

    MainWindow* m_window;
    QString m_outputDirectory;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    uint32_t m_layer = 0;
    std::vector<render::Rgb8> m_previous;
    std::vector<std::pair<QString, std::vector<render::Rgb8>>> m_saved;
    std::vector<Vec3> m_startPositions; // level 5 before any layer
    std::vector<Vec3> m_layerBefore;    // the layer's offsets before the level-1 edit
    std::vector<Vec3> m_smoothedBefore; // level 5's smoothed positions then
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cumadh::app
