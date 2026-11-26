#pragma once

// `cumadh --smoke-gpu-paint`: GPU texture painting against the CPU reference (PRD M4 "8 k paint
// stroke latency <= 32 ms" by the GPU; ARCHITECTURE ADR-023 (c), its pre-registered
// tolerance). Runs in the real application, so the render thread's paint engine does the
// work exactly as for a user's stroke; needs a Vulkan 1.3 device that paints on the GPU
// (lavapipe does: the Linux job runs it).
//
// On a wavy 48 x 48 plane with four UV islands (seams and gutters) at 1024 texels, for each
// case (every paint brush, with a stamp and with a stencil, in 8-bit sRGB, 8-bit linear
// two-channel, 16-bit, float and float two-channel stacks; and every blend mode in 8-bit sRGB
// and float) a fixed stroke of synthetic pen samples, in batches of three samples as the
// stroke worker gives them, painted on a layer over a pre-painted one:
//   1. by the CPU (paint::PaintStroke), the reference;
//   2. by the GPU (paint::GpuPaintStroke through PaintChannelTextures and the render thread),
//      read back at the end, as the app does;
//   3. by the GPU again on a fresh copy: bit-identical to 2 (determinism);
// then:
//   - GPU against CPU, layer and composite, every sample: within 1 LSB for integer formats,
//     |d| <= 2^-18 x max(1, |v|) for float; texels beyond that at most 0.05 % of the painted
//     texels;
//   - undo restores the layer exactly as the GPU read it back before the stroke, and the
//     GPU's composite of it is the one before the stroke bit for bit; redo the same after;
//   - display cases: the paint texture's GPU image (levels 0, 3, 6 of a few blocks and the
//     1 x 1 top level) holds exactly the bytes the CPU's block conversion gives the
//     read-back composite (render/texture_data.h blockLevels, BlockPyramid).
// Prints one line per case with its largest differences, then PASS or FAIL. Fails on any
// Vulkan validation error. Exit code 0 means pass.

#include "app/smoke_test.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <vector>

namespace cumadh::app {

class MainWindow;
class VulkanViewport;

// One case's outcome: empty `failure` when it passed; `summary` for the log.
struct GpuPaintCaseResult {
    QString name;
    QString failure;
    QString summary;
};

// Runs every case on `viewport`'s render thread (smoke_gpu_paint_cases.cpp), waiting for it.
std::vector<GpuPaintCaseResult> runGpuPaintCases(VulkanViewport& viewport);
// The two fallbacks (smoke_gpu_paint_fallback.cpp): through the app's PaintStrokeJob, a stroke
// whose tiles do not fit a tiny pool budget, and one whose jobs are all dropped (a render
// thread that has gone), each painted on the CPU instead, exactly as the CPU path paints it.
std::vector<GpuPaintCaseResult> runGpuPaintFallbacks(VulkanViewport& viewport);

class GpuPaintSmokeTest final : public QObject {
    Q_OBJECT

  public:
    explicit GpuPaintSmokeTest(MainWindow* window);
    // Starts once the viewport shows frames. Calls QCoreApplication::exit.
    void start();

  private:
    void onFramePresented();
    void run();
    void finish(SmokeResult result, const QString& message);

    MainWindow* m_window;
    bool m_started = false;
    bool m_finished = false;
    QTimer m_watchdog;
};

} // namespace cumadh::app
