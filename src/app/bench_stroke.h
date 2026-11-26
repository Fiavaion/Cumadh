#pragma once

// `cumadh --bench-stroke <faces> [--bench-strokes <n>]`: brush latency through the whole
// stroke pipeline (PRD §5 and M2: "Brush latency <= 16 ms at 5 M polys on active level";
// ARCHITECTURE §3), measured from pen sample to uploaded patch.
//
// It generates a quad torus subdivided until the shown level has at least <faces>
// faces, looks down on it at an angle, and draws <n> Sculpt strokes
// along the ring with synthetic mouse input delivered to the viewport through Qt's own
// input path (qt_handleMouseEvent) at kSampleRateHz, the rate of a common pen. The real
// pipeline then runs: PointerInputRecorder -> StrokeController -> StrokeWorker (dabs:
// ray cast, gather, falloff, Sculpt, undo record, setPositions, patch of the dirty
// leaves) -> render thread (patch upload). The brush radius is 2 % of the bounding
// box's diagonal.
//
// Latency, per patch batch: from the time the UI thread received the earliest pen
// sample behind it to the submission of the frame that copies it to the GPU and shows
// it (RenderThread::takePatchLatencies). This includes waiting for the display under FIFO
// presentation, and the render thread's own pacing by the screen's rate under MAILBOX
// (ADR-032): the window is put on the screen with the highest refresh rate, which the
// report names with the present mode and where the render thread's time went ("pacing").
// Reported beside it: sample to patch handed to the render thread (the stroke worker's
// part), the time patches waited on the render thread, the worker's time per batch
// applying dabs and building patches (normals), and the mean cost per editing dab of
// each phase: find (ray cast, gather, falloff, region scan), brush (the operator) and
// write (undo record, setPositions). Prints one
// JSON document (p50, p95, max) and exits 0, or non-zero with a message. Every stroke
// lands on the undo stack; the benchmark then undoes them all and checks the level's
// positions are back bit for bit.
//
// With --bench-stamp <name> the Sculpt brush uses that stamp of the stamp library, and
// with --bench-stencil <name> that stencil is shown, tiled, over the viewport (MUDBOX_PARITY
// §5): the cost of the stamp and stencil factors per vertex (sculpt/dab_alpha.h).

#include "app/viewport/render_thread.h"
#include "core/math/vec.h"

#include "app/bench_pen.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <chrono>
#include <cstdint>
#include <vector>

namespace cumadh::app {

class MainWindow;

struct StrokeBenchOptions {
    uint64_t minimumFaces = 5'000'000;
    int strokes = 20;
    QString stamp;   // a stamp for the Sculpt brush, or none
    QString stencil; // a stencil shown tiled, or none
    QString screen;  // --bench-screen: an index or part of a name; empty: the fastest screen
};

class StrokeBenchmark final : public QObject {
    Q_OBJECT

  public:
    static constexpr int kSampleRateHz = 200;
    static constexpr int kSamplesPerStroke = 120;

    StrokeBenchmark(MainWindow* window, const StrokeBenchOptions& options);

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
    StrokeBenchOptions m_options;
    Stage m_stage = Stage::WaitingForRenderer;
    int m_frame = 0;
    int m_level = 0;
    uint32_t m_baseQuads = 0;
    double m_buildSeconds = 0.0;
    int m_stroke = 0;
    int m_sample = 0;
    int m_timestamp = 0;
    std::vector<float> m_ringAngles;    // per stroke, where it starts on the ring
    std::vector<Vec3> m_startPositions; // the shown level's positions before the strokes
    std::vector<double> m_latencies;
    std::vector<double> m_uploads;
    std::vector<double> m_renderWaits;
    std::vector<double> m_compute;
    std::vector<FrameStages> m_stages; // the frames that showed patches (ADR-032)
    double m_refreshHz = 0.0;
    // The process's page faults and resident bytes at the first and after the last pen
    // sample, and the machine's free memory then (TD-009: paging at 40 M faces).
    uint64_t m_faultsBefore = 0;
    uint64_t m_faultsAfter = 0;
    uint64_t m_residentBefore = 0;
    uint64_t m_residentAfter = 0;
    uint64_t m_availableBefore = 0;
    double m_strokingSeconds = 0.0;
    std::chrono::steady_clock::time_point m_strokingStarted;
    uint64_t m_samplesSent = 0;
    float m_brushPixels = 0.0f;
    int m_undone = 0;
    BenchPenClock m_pen; // the pen's samples (bench_pen.h: leaves the timer resolution alone)
    QTimer m_watchdog;
    bool m_finished = false;
};

} // namespace cumadh::app
