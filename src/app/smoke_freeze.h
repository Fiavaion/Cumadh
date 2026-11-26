#pragma once

// `cumadh --smoke-freeze [--smoke-output <dir>]`: the freeze mask and its overlay in the real
// application (PRD M3 "Freeze (mask) painting, invert, clear, freeze by curvature/level
// border"; MUDBOX_PARITY §7 "frozen shown as blue overlay with adjustable opacity";
// ADR-014).
//
// A generated sphere at level 3. Mesh > Freeze > Invert Freeze freezes the whole level:
// the frame must change, and show the overlay's stripes (the pattern that keeps the
// overlay from being colour only, .claude/rules/accessibility.md), which the plain frame
// does not. Hiding the overlay, or an opacity of 0, must give back the plain frame pixel
// for pixel; showing it again the frozen one. Clear Freeze must give back the plain frame
// (the freeze stream patched through the partial-update path, every value back to 0). A
// bump is made, Freeze by Curvature freezes its rim and not the rest, and everything is
// undone from the Edit history: the plain frame, positions and an empty mask again. The
// frames are saved with --smoke-output. Fails on any Vulkan validation error.

#include "app/smoke_test.h"
#include "core/math/vec.h"
#include "render/renderer.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

namespace cumadh::app {

class MainWindow;
struct ReadbackImage;

class FreezeSmokeTest final : public QObject {
    Q_OBJECT

  public:
    FreezeSmokeTest(MainWindow* window, const QString& outputDirectory);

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
        // Checks the frame itself; empty if right.
        std::function<QString(const ReadbackImage&)> inspect = nullptr;
    };

    void buildSteps();
    bool load();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    void finish(SmokeResult result, const QString& message);
    // "wait" while a command runs, else empty.
    QString idle() const;
    // The share of the sphere's pixels whose brightness differs from the pixel half a
    // stripe period to the right by more than a stripe's darkening would.
    double stripedFraction(const ReadbackImage& image) const;

    MainWindow* m_window;
    QString m_outputDirectory;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    double m_plainStripes = 0.0;
    std::vector<render::Rgb8> m_previous;
    std::vector<std::pair<QString, std::vector<render::Rgb8>>> m_saved;
    std::vector<Vec3> m_startPositions;
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cumadh::app
