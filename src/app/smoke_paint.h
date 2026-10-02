#pragma once

// `cre --smoke-paint [--smoke-output <dir>]`: texture painting in the real application
// (PRD M4 "Texture painting ... paint layers with blend modes and opacity", "UV-based
// painting at 4 k / 8 k"; MUDBOX_PARITY §7 paint layers, §9; ADR-019).
//
// A plane of 32 x 32 quads with UVs over UDIM tile 1001, facing the camera, in lit
// shading. Steps, each on a frame read back from the GPU after the command's patches:
//   1. Paint Mode (the Paint menu's command): lit shading on, the Material panel open;
//   2. the Diffuse channel set up at 8192 x 8192: the picture as before (an empty channel
//      is transparent and shows the material's colour);
//   3. a red Paint Brush stroke across the plane through Qt's input path: the picture
//      changes, red along the stroke; the GPU texture read back, a painted 64 x 64 tile at
//      levels 0 and 3, holds exactly the bytes the composite's block gives
//      (render/texture_data.h blockLevels): the partial upload reached the GPU as built;
//   4. Undo: the layer's texels are empty again, the tile reads back all zero, and the
//      frame equals step 2's pixel for pixel;
//   5. Redo: step 3's frame again;
//   6. a new layer and a green stroke across the red one;
//   7. the top layer's blend mode set to Multiply (a layer command): the picture changes
//      where the strokes cross, and the crossing tile on the GPU equals the composite.
// --smoke-output saves the frames. Fails on any Vulkan validation error. Exit code 0 means
// pass.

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

namespace cre::app {

class MainWindow;
struct ReadbackImage;

class PaintSmokeTest final : public QObject {
    Q_OBJECT

  public:
    PaintSmokeTest(MainWindow* window, const QString& outputDirectory);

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
        QString savedAs = QString();
        QString sameAs = QString(); // the frame must equal this saved one, pixel for pixel
        std::function<QString(const ReadbackImage&)> inspect = nullptr;
    };

    void buildSteps();
    bool load();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    void finish(SmokeResult result, const QString& message);
    QString idle() const;
    // A stroke from `from` to `to` (viewport pixels) through Qt's input path.
    void stroke(QPointF from, QPointF to);
    // The viewport pixel of the plane's point (x, y).
    QPointF pixelOf(float x, float y) const;
    // The GPU texture of tile 1001 at mip `level`, block (bx, by), against the bytes the
    // composite's block gives (empty if equal); `zero`: must also be all zero.
    QString checkTile(int bx, int by, int level, bool zero);

    MainWindow* m_window;
    QString m_outputDirectory;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    int m_timestamp = 0;
    std::vector<render::Rgb8> m_previous;
    std::vector<std::pair<QString, std::vector<render::Rgb8>>> m_saved;
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cre::app
