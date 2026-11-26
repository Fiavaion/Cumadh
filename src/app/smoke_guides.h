#pragma once

// `cumadh --smoke-guides [--smoke-output <dir>] [--golden-dir <tests/golden> [--golden-write]]`:
// guide curves in the real application (PRD M5 "Guide curves painted on surface ->
// orientation-field constraints" and its must "Guide curves visibly steer edge flow on the
// test head (loops around eyes/mouth) — visual golden test with reviewer sign-off"; ADR-026).
//
// The test head (core/mesh/primitives.h makeTestHead) at level 1, seen from the front. With
// Mirror on World X, a loop drawn round the right eye through Qt's input path (Mesh > Guide
// Curves > Draw Guide Curves) must come with its mirror image round the left eye; undone.
// Then, Mirror off, loops round both eyes and the mouth: three curves, each on the history,
// drawn as orange lines in the viewport; a Ctrl stroke across the mouth's loop erases it and
// undo brings it back; undo and redo of a curve. Then Mesh > Remesh twice to 10 000 quads,
// without and with the curves; each new base is shown in wireframe with the curves' lines
// over it and saved as the golden tests/golden/guides_off.png and guides_on.png (the
// reviewer's pair), and the mean angle between the new edges near the curves and the curves
// (remesh/guide_field.h) must be well below the unguided one. Undo of a remesh brings the old
// base and its curves back. Fails on any Vulkan validation error.
//
// The two remeshed frames are compared with their goldens only in MSVC builds, where they
// were signed off: QuadriFlow shuffles with std::shuffle, whose sequence is each standard
// library's own, so libstdc++ and libc++ give other (equally valid) quads. There the
// alignment check above judges those steps alone (ADR-026 amendment, 2026-10-10).

#include "app/smoke_test.h"
#include "core/math/vec.h"
#include "render/renderer.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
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
struct ReadbackImage;

class GuidesSmokeTest final : public QObject {
    Q_OBJECT

  public:
    GuidesSmokeTest(MainWindow* window, QString outputDirectory, QString goldenDirectory, bool writeGolden);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

    // The golden images' size (a reduction of the 800 x 600 viewport, app/golden_image.h)
    // and how far a frame may differ from them.
    static constexpr int kGoldenWidth = 600;
    static constexpr int kGoldenHeight = 450;
    static constexpr double kGoldenMeanTolerance = 2.0;
    static constexpr int kGoldenPixelTolerance = 48;
    static constexpr double kGoldenOutlierFraction = 0.02;

  private:
    struct Step {
        QString name;
        std::function<void()> act;
        // Empty once the step's work is done and right; "wait" to keep waiting.
        std::function<QString()> check;
        bool pictureChanges = false;
        QString golden = QString(); // compare (or write) the frame as tests/golden/<golden>.png
        bool remeshed = false;      // the frame shows a QuadriFlow result: golden on MSVC only
    };

    void buildSteps();
    void buildRemeshSteps();
    bool load();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    void finish(SmokeResult result, const QString& message);
    QString idle() const;
    QString checkGolden(const ReadbackImage& image, const QString& name);
    // A stroke through Qt's input path along `pixels` (viewport logical pixels).
    void stroke(const std::vector<QPointF>& pixels, Qt::KeyboardModifiers modifiers);
    // The test head's loop `loop` (testHeadLoops) as viewport pixels.
    std::vector<QPointF> loopPixels(std::size_t loop) const;
    std::size_t curveCount() const;
    // The remesh's measured alignment (guide_field.h) of the shown object's base.
    double alignment() const;
    // Shows the test head's loops, lifted, as the overlay (after a remesh the object's own
    // curves belong to the old base and are not drawn).
    void showLoops();

    MainWindow* m_window;
    QString m_outputDirectory;
    QString m_goldenDirectory;
    bool m_writeGolden;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    int m_timestamp = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    bool m_remeshDone = false;
    bool m_remeshOk = false;
    QString m_remeshMessage;
    double m_unguided = 0.0;     // the alignment without guides
    uint64_t m_strokesSent = 0;  // strokes sent through the input path
    QElapsedTimer m_sinceStroke; // since the last one was sent
    std::vector<render::Rgb8> m_previous;
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cumadh::app
