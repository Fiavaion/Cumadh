#pragma once

// `cumadh --smoke-uv [--smoke-output <dir>]`: Auto UV in the real application (PRD M5
// "xatlas integration: auto unwrap ... symmetry unwrap, packing with margin, UDIM
// distribution, UV editor view (view-only in MVP)"; ADR-025).
//
// A generated head (a quad sphere shaped with a nose and a jaw, mirrored in X, no UVs) with
// one subdivision level, in lit shading with a checker texture on its Diffuse channel.
//   dialog        the Auto UV dialog: every field named, labelled, with a mnemonic of its own.
//   auto-uv       Mesh > UV > Auto UV's command with symmetry X at 1 k, margin 4: the history
//                 gets "Auto UV", the base and the level get UVs, they overlap nowhere, the
//                 picture changes (the checker now lies on the head) and the UV Layout panel
//                 comes forward with its charts drawn over tile 1001.
//   undo, redo    give back the UVs bit for bit and the frames from before and after.
//   paint asked   with a paint channel set up, Auto UV asks first: answered Cancel, nothing
//                 changes; answered Unwrap (two UDIM tiles this time), the UVs are replaced
//                 and the paint is left as it was.
// With --smoke-output the checked frames and the UV Layout picture are saved as PNG files.
// Fails on any Vulkan validation error.

#include "app/smoke_test.h"
#include "core/math/vec.h"
#include "render/renderer.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

namespace cumadh::app {

class MainWindow;
struct ReadbackImage;

class UvSmokeTest final : public QObject {
    Q_OBJECT

  public:
    UvSmokeTest(MainWindow* window, const QString& outputDirectory);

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
    };

    void buildSteps();
    bool load();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    void save(const QImage& image, const QString& name) const;
    void finish(SmokeResult result, const QString& message);
    // "wait" while a command or an unwrap runs, else empty.
    QString idle() const;

    MainWindow* m_window;
    QString m_outputDirectory;
    QTemporaryDir m_scratch; // the checker texture
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    std::vector<render::Rgb8> m_previous;
    std::vector<std::pair<QString, std::vector<render::Rgb8>>> m_saved;
    std::vector<Vec2> m_unwrapped; // the base's UVs after the first Auto UV
    std::size_t m_historyBefore = 0;
    QStringList m_questions;
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cumadh::app
