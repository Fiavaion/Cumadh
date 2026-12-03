#pragma once

// `cumadh --smoke-remesh [--smoke-output <dir>]`: Mesh > Remesh in the real application (PRD
// M5 "QuadriFlow integration" and "Project multires detail from old mesh onto new remeshed
// base"; ADR-024).
//
// The dialog first: its fields labelled, its check boxes described (saved as an image).
// Then a generated sphere with UVs, a Diffuse paint channel, two levels and a bump sculpted
// at level 2. The remesh runs
// through the controller (the dialog's request, no question asked) on its background job;
// then the new mesh must be all quads at the base, with its levels rebuilt and the top one
// shown, "Remesh" on the history, no paint, and its level 2 must look like the old level 2 (the bump
// carried over by reprojection). Its base is shown with the wireframe (the frame to look
// at, saved with --smoke-output), then level 2 again; Undo must give back the old mesh, its
// paint and its picture pixel for pixel, Redo the new one's. Then Auto UV on the remeshed
// model, a new Diffuse channel and a red dab (the paint lands in the new UVs: UV coverage is
// built for them, not taken from the old mesh's, MultiresMesh::uvGeneration), and Undo back
// through the dab (the frame before it again, pixel for pixel), Auto UV (no UVs) and the
// remesh (the old mesh and its own paint). With --smoke-output, then the Head and Skull
// starters remeshed at the dialog's defaults and close-ups of each, shaded at the top level and
// wireframed at the base (remesh_NN_<starter>_<stage>_<place>.png; remesh rework R6). Fails
// on any Vulkan validation error.

#include "app/smoke_test.h"
#include "core/math/vec.h"
#include "render/renderer.h"

#include <QObject>
#include <QPointF>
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

class RemeshSmokeTest final : public QObject {
    Q_OBJECT

  public:
    RemeshSmokeTest(MainWindow* window, const QString& outputDirectory);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    enum class Picture { Changes, Any };

    struct Step {
        QString name;
        std::function<void()> act;
        // Empty once the step's work is done and right; "wait" to keep waiting.
        std::function<QString()> check;
        Picture picture = Picture::Changes;
        QString savedAs = QString(); // keep (and save) the frame under this name
        QString sameAs = QString();  // the frame must equal this saved one
        // The most of the frame that may differ from `like` (another saved frame).
        QString like = QString();
        double likeAtMost = 0.0;
    };

    void buildSteps();
    void buildUvPaintSteps();
    void buildStarterSteps();
    // A short paint stroke from `from` to `to` (viewport pixels), released at `to`.
    void dab(QPointF from, QPointF to);
    bool load();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    void finish(SmokeResult result, const QString& message);
    QString idle() const;

    MainWindow* m_window;
    QString m_outputDirectory;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    bool m_remeshDone = false;
    bool m_remeshOk = false;
    QString m_remeshMessage;
    std::vector<Vec3> m_oldPositions;    // the old mesh's level 2
    const void* m_newDocument = nullptr; // the remeshed model's paint, which Undo must swap out
    int m_timestamp = 1000;
    std::vector<render::Rgb8> m_previous;
    std::vector<std::pair<QString, std::vector<render::Rgb8>>> m_saved;
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cumadh::app
