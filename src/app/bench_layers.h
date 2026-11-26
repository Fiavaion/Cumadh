#pragma once

// `cumadh --bench-layers <faces> [--bench-toggles <n>] [--bench-band <percent>]`: PRD M3
// "Layer stack of 10 layers at level 5 on a 5 M mesh: toggling visibility < 100 ms",
// measured end to end.
//
// It generates a quad torus whose level 5 has at least <faces> faces, adds 10 sculpt
// layers at level 5 (AddLayerCommand) and fills each with a band of relief along
// <percent> of the ring (default 15: neighbouring bands overlap by half; 100: every layer
// covers the whole level), before showing it. Then it toggles the layers'
// visibility <n> times (default 40: layer i % 10, off and on in turn) through
// LayerController::setVisible, the path the Layers panel's check box takes: a command on
// the level worker that recomputes the layer's vertices and patches their BVH leaves,
// sent straight to the render thread.
//
// Per toggle: from the call to the submission of the frame that copies the patch to the
// GPU and shows it (RenderThread::takePatchLatencies, the source time being the
// request), and from the call to the command being back on the history (the job).
// The render thread presents FIFO, so the first includes waiting for the display; the
// report names the refresh rate. After the toggles every layer is visible again and the
// level must equal its state before them bit for bit. Prints one JSON document (p50,
// p95, max) and exits 0, or non-zero with a message.

#include "core/math/vec.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <vector>

namespace cumadh::app {

class MainWindow;

struct LayerBenchOptions {
    uint64_t minimumFaces = 5'000'000;
    int toggles = 40;
    float band = 0.15f; // each layer's share of the ring, (0, 1]
};

class LayerBenchmark final : public QObject {
    Q_OBJECT

  public:
    static constexpr int kLayers = 10;
    static constexpr int kLevel = 5;

    LayerBenchmark(MainWindow* window, const LayerBenchOptions& options);

    // Starts once the viewport shows frames. Calls QCoreApplication::exit.
    void start();

  private:
    enum class Stage { WaitingForRenderer, WarmingUp, Toggling, Done };

    void onFramePresented();
    void load();
    void toggleNext();
    void poll();
    void report();
    void fail(const QString& message);

    MainWindow* m_window;
    LayerBenchOptions m_options;
    Stage m_stage = Stage::WaitingForRenderer;
    int m_frame = 0;
    uint32_t m_baseQuads = 0;
    uint64_t m_faces = 0;
    double m_buildSeconds = 0.0;
    double m_layerSeconds = 0.0;
    std::vector<uint32_t> m_ids;
    std::vector<uint64_t> m_layerVertices; // non-zero offsets per layer
    int m_toggle = 0;
    bool m_waitingForJob = false;
    uint64_t m_requestedNs = 0;
    std::vector<Vec3> m_startPositions;
    std::vector<double> m_latencies;
    std::vector<double> m_jobs;
    double m_refreshHz = 0.0;
    QTimer m_poller;
    QTimer m_watchdog;
    bool m_finished = false;
};

} // namespace cumadh::app
