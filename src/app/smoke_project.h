#pragma once

// `cre --smoke-project`: projects, map extraction and export in the real application
// (PRD D11, M4 "Paint layers survive .cre save/load bit-exactly", "Map extraction",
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
//   6. Export as FBX: the file reads back with the level's vertex count;
//   7. the Extract Texture Maps and Export dialogs: every control is a Tab stop with a
//      name (its own, its label's or its text), and no two mnemonics clash;
//   8. New Project: an empty scene, untitled and unmodified.
// Exit code 0 means pass.

#include "app/smoke_test.h"

#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>
#include <memory>
#include <vector>

namespace cre {
struct Scene;
}

namespace cre::app {

class MainWindow;

class ProjectSmokeTest final : public QObject {
    Q_OBJECT

  public:
    explicit ProjectSmokeTest(MainWindow* window);
    void start();

  private:
    struct Step {
        QString name;
        std::function<void()> act;
        std::function<QString()> check; // empty: done; "wait": not yet; else the failure
    };
    void buildSteps();
    void tick();
    void finish(SmokeResult result, const QString& message);

    MainWindow* m_window;
    QTemporaryDir m_folder;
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
    QString m_jobFailure; // null until the failing job's done ran
    QString m_lastMessage;
};

// Every focusable control of `dialog` is in its Tab order and has a name a screen reader
// can read; no two mnemonics in it are the same letter. Empty if so, else the problems.
QString checkDialogKeyboard(QWidget* dialog);

} // namespace cre::app
