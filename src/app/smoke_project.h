#pragma once

// `cumadh --smoke-project`: projects, map extraction and export in the real application
// (PRD D11, M4 "Paint layers survive .cumadh save/load bit-exactly", "Map extraction",
// "Export OBJ/FBX with maps"; MUDBOX_PARITY §1, §6, §12; ADR-020, ADR-021).
//
// A UV-mapped grid at level 2 with sculpted detail, a sculpt layer and a freeze mask, a
// material and a light rig. Steps:
//   1. the imported-like scene is modified (title marked); Save writes the file, after
//      which nothing is modified and the file is first in Open Recent;
//   2. a material change marks the project modified again;
//   3. the M2 B2 rule: Open while a level job runs is refused, saying why;
//   4. Open brings back every level's positions, detail, layers and mask bit for bit, the
//      material, the lights and the camera, unmodified;
//   5. Extract Texture Maps (normal and displacement, 16-bit PNG, level 0 from level 2):
//      the tile files exist and the normal map is the material's Normal texture;
//   6. Import Displacement Map as Layer (MUDBOX_PARITY §6, ADR-031) with that displacement
//      map onto level 2: a new current layer of that name, level 2 moved and the frame
//      changed; Edit > Undo brings back every position bit for bit and the frame before
//      the import, Redo the imported positions bit for bit; an autosave asked for while the
//      import job runs is deferred with the window's refusal, and taken once it has finished;
//   7. Export as FBX: the file reads back with the level's vertex count;
//   8. the Extract Texture Maps, Import Displacement Map and Export dialogs: every control
//      is a Tab stop with a name (its own, its label's or its text), and no two mnemonics
//      clash;
//   9. New Project: an empty scene, untitled and unmodified.
// With `outputDirectory` (--smoke-output) the frames of step 6 are saved there as PNG.
// Exit code 0 means pass.

#include "app/smoke_test.h"
#include "core/math/vec.h"
#include "render/renderer.h"

#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace cumadh {
struct Scene;
}

namespace cumadh::app {

class AutosaveController;
class MainWindow;
class RecoverySession;

class ProjectSmokeTest final : public QObject {
    Q_OBJECT

  public:
    ProjectSmokeTest(MainWindow* window, QString outputDirectory);
    ~ProjectSmokeTest() override;
    void start();

  private:
    struct Step {
        QString name;
        std::function<void()> act;
        std::function<QString()> check; // empty: done; "wait": not yet; else the failure
    };
    void buildSteps();
    // Step 6 (see above).
    void addImportSteps();
    // Asks for a frame and returns "wait" until it is read back, then keeps it as `name`
    // (saved as PNG with an output folder) and returns empty, or the failure.
    QString capture(const QString& name);
    void tick();
    void finish(SmokeResult result, const QString& message);

    MainWindow* m_window;
    QString m_outputDirectory;
    QTemporaryDir m_folder;
    std::unique_ptr<RecoverySession> m_session; // after m_folder: destroyed before it
    std::unique_ptr<AutosaveController> m_autosave;
    std::shared_ptr<Scene> m_original;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    bool m_acted = false;
    int m_ticks = 0;
    QTimer m_timer;
    // What the controllers reported last.
    int m_saved = -1; // -1 none, 0 failed, 1 ok
    int m_opened = -1;
    int m_extracted = -1;
    int m_exported = -1;
    int m_imported = -1;
    QString m_refusedDuringImport; // MainWindow::sceneChangeRefused() with the import running
    bool m_autosavedDuringImport = false;
    QString m_autosaveWhy;
    std::vector<Vec3> m_beforeImport; // level 2's positions
    std::vector<Vec3> m_afterImport;
    bool m_captureRequested = false;
    std::map<QString, std::vector<render::Rgb8>> m_frames;
    QString m_jobFailure; // null until the failing job's done ran
    QString m_lastMessage;
};

// Every focusable control of `dialog` is in its Tab order and has a name a screen reader
// can read; no two mnemonics in it are the same letter. Empty if so, else the problems.
QString checkDialogKeyboard(QWidget* dialog);

} // namespace cumadh::app
