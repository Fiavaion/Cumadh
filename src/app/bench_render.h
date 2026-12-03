#pragma once

// `cumadh --bench-render [--bench-generate <triangles>] [--bench-frames <n>]
// [--bench-shading matcap|lit|flat] [--bench-filters none|ao|cavity|both]
// [--bench-viewport <w>x<h>] [--bench-textured] [mesh]`: the viewport performance
// benchmark (PRD §5 and M1: "20 M-poly OBJ renders at >= 30 fps on RTX 4060 / M2 in
// matcap mode"; PRD §7 benchmark binary). --bench-shading lit measures the lit mode
// (PRD M4, ADR-018) with the default lights and studio environment; --bench-textured
// gives the generated torus UVs over two UDIM tiles and a 2048 x 2048 diffuse texture and
// normal map per tile, so the textured shaders and the display vertices' seams are
// measured too. --bench-filters turns the viewport filters on (ADR-035) at their default
// settings, and --bench-viewport sizes the viewport (the panels hidden), so their cost can be
// measured at a given resolution such as 1920 x 1080.
//
// It loads `mesh` or generates a closed quad torus of about `triangles` triangles
// (core/mesh/primitives.h: nothing large is committed), uploads it, then renders
// frames while the camera orbits the model once:
//   1. on screen: the real viewport, rendered on its thread and presented as it always
//      is (ADR-032: MAILBOX paced to two frames per refresh where offered, else FIFO; the
//      report names the mode). Reports the CPU time between presented frames and GPU
//      timestamps around each frame;
//   2. off screen: the same frames into an image that is never presented, so the rate
//      is not capped by the display (render/offscreen_frames.h).
// Then it prints one JSON document on stdout (mean, p50 and p95 frame times, fps,
// load and upload times, GPU memory) and exits 0, or non-zero with a message.
//
// Throughout both phases a UI-thread timer ticks every kUiProbeMs; how late each tick
// arrives ("uiTimerLatenessMs") shows how long rendering keeps the UI thread from
// handling events (ARCHITECTURE §7, ADR-006).

#include <QElapsedTimer>
#include <QObject>
#include <QSize>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <vector>

namespace cumadh::app {

class MainWindow;
struct OffscreenRun;

struct BenchOptions {
    QString meshPath;               // read this mesh file, or ...
    uint64_t generateTriangles = 0; // ... generate a torus of this many triangles
    int frames = 300;               // measured frames per phase
    bool lit = false;               // lit shading instead of the matcap
    bool textured = false;          // generated torus only: UVs and textures
    bool flat = false;              // flat shading instead of the matcap
    bool ambientOcclusion = false;  // the viewport filters (ADR-035)
    bool cavity = false;
    QSize viewport; // empty: the window's own size
};

class RenderBenchmark final : public QObject {
    Q_OBJECT

  public:
    RenderBenchmark(MainWindow* window, const BenchOptions& options);

    // Starts once the viewport shows frames. Calls QCoreApplication::exit.
    void start();

  private:
    enum class Stage { WaitingForRenderer, WarmingUp, Measuring, Done };

    void onFramePresented();
    void load();
    void orbit(int frame);
    void finishOnScreen();
    void report(const OffscreenRun& run, const std::vector<double>& onScreenGpu);
    void fail(const QString& message);
    QString displayText() const; // the report's "display": shading and filters
    void onUiProbe();

    MainWindow* m_window;
    BenchOptions m_options;
    Stage m_stage = Stage::WaitingForRenderer;
    int m_frame = 0;
    float m_startYaw = 0.0f;
    QElapsedTimer m_clock;
    qint64 m_lastPresentNs = 0;
    std::vector<double> m_presentIntervalsMs;
    double m_loadSeconds = 0.0;
    double m_uploadSeconds = 0.0;
    QString m_source;
    QTimer m_watchdog;
    bool m_finished = false;
    QTimer m_uiProbe;
    qint64 m_lastProbeNs = 0;
    std::vector<double>* m_probeSink = nullptr; // where lateness goes; null = not recording
    std::vector<double> m_onScreenLatenessMs;
    std::vector<double> m_offScreenLatenessMs;
};

} // namespace cumadh::app
