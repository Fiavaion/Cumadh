#pragma once

// `cre --bench-dab <faces> [--bench-dabs <n>]`: brush latency (PRD §5 and M2: "Brush
// latency <= 16 ms at 5 M polys on active level"; ARCHITECTURE §3 stroke pipeline).
//
// It generates a quad torus and subdivides it until the shown level has at least
// `faces` faces (a base of up to about 10 000 quads: 5 M faces is level 5 of a 70 x 70
// torus, 40 M is level 6 of a 99 x 99 one), shows that level, then runs `n` dabs, one
// per presented frame, along the part of the ring facing the camera, the way the
// stroke worker (M2's next slice) will:
//   raycast   the BVH ray cast from the eye towards the dab (a point of the tube's
//             centre line, so every ray hits);
//   gather    the BVH gather of the vertices within 2 % of the bounding box's diagonal;
//   displace  each moves along its normal by a smooth falloff (the new positions);
//   apply     MultiresMesh::setPositions: offsets, the edit recorded for re-smoothing,
//             the dirty leaves marked and their boxes refit;
//   normals   the patch of the dirty leaves and their neighbours: positions copied,
//             normals recomputed (core/bvh/vertex_patch.h);
//   upload    on the render thread: the patch copied into the vertex buffers
//             (gpu::Device::uploadRegions), including the wait for frames in flight;
//   frame     the GPU time of the frame that shows the dab (timestamps).
// The latency is the CPU edit plus the upload (raycast .. upload), which the PRD's
// 16 ms budget covers; the frame follows it. The work runs on the UI thread here,
// where the stroke worker will run it later; the numbers are the same work.
// Prints one JSON document (p50, p95 and max per phase) and exits 0, or non-zero with
// a message.

#include <QObject>
#include <QString>
#include <QTimer>

#include <chrono>
#include <cstdint>
#include <vector>

namespace cre::app {

class MainWindow;

struct DabBenchOptions {
    uint64_t minimumFaces = 5'000'000;
    int dabs = 200;
};

class DabBenchmark final : public QObject {
    Q_OBJECT

  public:
    DabBenchmark(MainWindow* window, const DabBenchOptions& options);

    // Starts once the viewport shows frames. Calls QCoreApplication::exit.
    void start();

  private:
    enum class Stage { WaitingForRenderer, WarmingUp, Measuring, Done };
    struct DabTimes {
        double raycast = 0.0;
        double gather = 0.0;
        double displace = 0.0;
        double apply = 0.0;
        double normals = 0.0;
        std::size_t vertices = 0;
        std::size_t patchVertices = 0;
    };

    void onFramePresented();
    void load();
    void dab();
    void report();
    void fail(const QString& message);

    MainWindow* m_window;
    DabBenchOptions m_options;
    Stage m_stage = Stage::WaitingForRenderer;
    int m_frame = 0;
    int m_dab = 0;
    int m_level = 0;
    uint32_t m_baseQuads = 0;
    double m_buildSeconds = 0.0;
    double m_uploadSeconds = 0.0;
    float m_radius = 0.0f;
    std::vector<DabTimes> m_times;
    QTimer m_watchdog;
    bool m_finished = false;
};

} // namespace cre::app
