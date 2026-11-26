#pragma once

// `cumadh --smoke-multires <mesh> [--smoke-output <dir>]`: subdivision levels in the real
// application (PRD M2, MUDBOX_PARITY §7 and §8).
//
// Keys go through Qt's input pipeline and shortcut map as in `--smoke-nav`: Shift+D
// adds levels up to 5, Page Down and Page Up step between them (the picture changes,
// and stepping back restores the same frame), and the Objects panel and status bar
// show the level. A tiny memory budget makes Shift+D refuse with the estimate shown.
// Then the PRD M2 propagation check: detail is sculpted at level 5, level 2 gets a
// bump, and back at level 5 the bump is there, smoothly, with the level-5 detail
// unchanged in its tangent frames (checked numerically; with --smoke-output the
// frames before and after are saved as PNG files to look at). Finally Delete Highest
// Level, a budget that the next level fits beside the levels but not beside the
// history holding the deleted one (refused), and Delete Lower Levels. Fails on any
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
#include <vector>

namespace cumadh::app {

class MainWindow;
struct ReadbackImage;

class MultiresSmokeTest final : public QObject {
    Q_OBJECT

  public:
    MultiresSmokeTest(MainWindow* window, const QString& outputDirectory);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    enum class Picture { Changes, Same, Any };

    struct Step {
        QString name;
        std::function<void()> act;
        // Returns an empty string once the step's work (a build, an upload) is done
        // and its result is right; "wait" to keep waiting; anything else fails.
        std::function<QString()> check;
        Picture picture = Picture::Changes;
        QString savedAs = QString(); // non-empty: the frame is kept under this name (and saved)
    };

    void buildSteps();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    void finish(SmokeResult result, const QString& message);
    void key(int key, Qt::KeyboardModifiers modifiers);
    QString levelIs(std::size_t active, std::size_t highest) const;

    MainWindow* m_window;
    QString m_outputDirectory;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    int m_directTriggers = 0;
    int m_refusals = 0;
    uint64_t m_historyBytes = 0; // what the history held when the budget step ran
    std::vector<render::Rgb8> m_previous;
    std::vector<std::pair<QString, std::vector<render::Rgb8>>> m_saved;
    std::vector<Vec3> m_detailBefore;   // level-5 offsets in their frames, before the edit
    std::vector<Vec3> m_smoothedBefore; // level-5 smoothed positions, before the edit
    Vec3 m_bumpCentre;
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cumadh::app
