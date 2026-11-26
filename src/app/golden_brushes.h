#pragma once

// `cumadh --golden-brushes --golden-dir <tests/golden> [--golden-write] [--smoke-output <dir>]`:
// the image half of the brushes' golden tests (PRD M2 "Each brush has a golden-image
// test: fixed stroke on a fixed sphere at level 3 matches reference within tolerance";
// PRD §7). ctest runs it as cumadh_golden_brushes (label gpu).
//
// For each brush it reads tests/golden/brush_<id>.json (sculpt/stroke_fixture.h), builds
// the level-3 quad sphere, replays the recorded stroke through the StrokeEngine (the
// same code the CPU golden test checks position by position, and that the stroke
// worker runs), shows the result in the viewport with the fixture's camera (matcap, no
// grid, ground or wireframe) and reads the frame back. The frame's central 4:3 region
// is averaged down to kWidth x kHeight pixels, so the check does not depend on the
// screen's scale factor or the window's exact size, and compared with
// tests/golden/brush_<id>.png:
//   - the mean absolute difference over all channels must be at most kMeanTolerance
//     (0-255 levels), and
//   - at most kOutlierFraction of the pixels may differ by more than kPixelTolerance in
//     some channel (edges of the silhouette move by a pixel between GPUs and drivers).
// Each brush's image must also differ from the image before its stroke (the stroke
// shows): the unsculpted sphere's, or for a fixture that comes after another (Smooth
// after Sculpt) that one's. Brushes are shown in BrushKind order, except that a fixture
// waits until the one it comes after has been shown (Fill after Knife).
// --golden-write rewrites the PNGs instead (tools/regen_golden.py brushes --images);
// look at them before committing. --smoke-output saves the full frames and the reduced
// images for inspection. Exit code 0 means pass.

#include "app/smoke_test.h"

#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <QMap>

#include <cstddef>
#include <functional>

namespace cumadh::app {

class MainWindow;

class GoldenBrushTest final : public QObject {
    Q_OBJECT

  public:
    static constexpr int kWidth = 200;
    static constexpr int kHeight = 150;
    static constexpr double kMeanTolerance = 2.0;
    static constexpr int kPixelTolerance = 24;
    static constexpr double kOutlierFraction = 0.01;
    // The stroke must change at least this fraction of the reduced image.
    static constexpr double kVisibleFraction = 0.001;

    GoldenBrushTest(MainWindow* window, QString goldenDir, bool write, QString outputDir);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    void onFramePresented();
    // Shows brush `index`'s result (or the unsculpted sphere for index -1).
    QString show(int index);
    // The next brush to show: the first not yet shown whose baseline has been; -1 if none.
    int nextIndex();
    // The image a brush's stroke is compared with: "plain", or the id of the fixture it
    // comes after ("sculpt"). Read from its fixture once.
    QString baselineOf(std::size_t index);
    void captured();
    void finish(SmokeResult result, const QString& message);

    MainWindow* m_window;
    QString m_goldenDir;
    bool m_write;
    QString m_outputDir;
    int m_index = -1; // -1: the unsculpted sphere
    int m_warmup = 0;
    int m_settle = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    QMap<QString, QImage> m_images;     // reduced images shown so far, by name ("plain", "sculpt")
    QString m_baseline;                 // the image before the current stroke
    QMap<QString, QString> m_baselines; // baselineOf() by brush id
    QStringList m_log;
    QTimer m_watchdog;
};

} // namespace cumadh::app
