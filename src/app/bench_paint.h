#pragma once

// `cumadh --bench-paint <faces> [--bench-strokes <n>] [--bench-side <texels>]
//  [--bench-pen-speed <px per sample>] [--bench-spacing <fraction of the radius>]`: paint stroke
// latency through the whole pipeline (PRD M4 must: "8 k paint stroke latency <= 32 ms";
// ADR-019 as amended by the M4 paint slice).
//
// A gently wavy plane of about <faces> quads over [0, 1]^2 whose four quadrants are four
// UV islands in UDIM tile 1001 (the CPU benchmark cumadh_paint_bench's plane), facing the
// camera. Paint mode, the Diffuse channel set up at <side> (8192) texels, the Paint Brush
// at Size 50 px. One stroke first, not measured, builds the UV coverage map; then <n>
// strokes of 120 pen samples each at 200 Hz, through Qt's input path, each a circle-like
// path 10 px per sample (about two dabs per sample at the default spacing, as
// cumadh_paint_bench). The real pipeline runs: PointerInputRecorder -> StrokeController ->
// StrokeWorker (paint dabs, composite of the dirtied tiles, their blocks and mip texels)
// -> render thread (partial texture copies recorded into the next frame).
//
// Latency, per batch: from the time the UI thread received the earliest pen sample behind
// it to the submission of the frame that copies it to the GPU and shows it
// (RenderThread::takePatchLatencies, as --bench-stroke). Painting runs on the GPU where the
// renderer can (ADR-023) and on the CPU with --paint-cpu; the report names the path and, on
// the GPU, the paint jobs' GPU time (timestamps) per job and per dab. Beside it the worker's milliseconds
// per batch and per dab by phase (find: triangles; paint: texels; flush: composite and GPU
// blocks), the pen-up undo record per stroke, the render thread's recording time, and the
// 64 x 64 tiles sent. Every stroke lands on the history; the benchmark then undoes them
// all and checks the layer and the composite are empty again (bit-exact undo). Prints one
// JSON document and exits 0, or non-zero with a message.

#include "app/stroke_controller.h"
#include "app/viewport/render_thread.h"
#include "render/paint_engine.h"

#include "app/bench_pen.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <vector>

namespace cumadh::app {

class MainWindow;

struct PaintBenchOptions {
    uint64_t faces = 1'000'000;
    int strokes = 10;
    int side = 8192;
    float pixelsPerSample = 10.0f; // pen speed: 10 px at 200 Hz is 2000 px/s
    float spacing = 0.0f;          // dab spacing, a fraction of the radius; 0: the brush's default
    QString screen;                // --bench-screen: an index or part of a name; empty: the fastest
};

class PaintBenchmark final : public QObject {
    Q_OBJECT

  public:
    static constexpr int kSampleRateHz = 200;
    static constexpr int kSamplesPerStroke = 120;
    static constexpr float kBrushPixels = 50.0f;
    static constexpr double kBudgetMs = 32.0; // PRD M4
    // A timing target counts as met within 10 % of it (PRD §5, user decision 2026-11-27).
    static constexpr double kTolerance = 1.10;

    PaintBenchmark(MainWindow* window, const PaintBenchOptions& options);

    // Starts once the viewport shows frames. Calls QCoreApplication::exit.
    void start();

  private:
    enum class Stage { WaitingForRenderer, WarmingUp, Stroking, Undoing, Done };

    void onFramePresented();
    void load();
    void tick();
    void strokesDone();
    void undoNext();
    void report();
    void fail(const QString& message);

    MainWindow* m_window;
    PaintBenchOptions m_options;
    Stage m_stage = Stage::WaitingForRenderer;
    int m_frame = 0;
    uint32_t m_quads = 0;
    double m_buildSeconds = 0.0;
    double m_setupSeconds = 0.0;
    int m_stroke = -1; // -1: the warm-up stroke
    int m_sample = 0;
    int m_timestamp = 0;
    std::vector<double> m_latencies;
    std::vector<double> m_uploads;
    std::vector<double> m_compute;
    std::vector<FrameStages> m_stages;                   // the frames that showed patches (ADR-032)
    std::vector<render::PaintEngine::Timing> m_gpuTimes; // GPU paint jobs (ADR-023)
    double m_refreshHz = 0.0;
    int m_undone = 0;
    StrokeController::Totals m_afterWarmup; // the worker's totals before the measured strokes
    BenchPenClock m_pen; // the pen's samples (bench_pen.h: leaves the timer resolution alone)
    QTimer m_watchdog;
    bool m_finished = false;
};

} // namespace cumadh::app
