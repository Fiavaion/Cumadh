#pragma once

// File > New, Open, Save, Save As and Open Recent for .cumadh projects (MUDBOX_PARITY §1
// File menu, §8 Ctrl+N / Ctrl+O / Ctrl+S; PRD D11, M4 "Paint layers survive .cumadh save/load
// bit-exactly"; ADR-020).
//
// What a project holds: the scene (objects, levels, sculpt layers, freeze), each object's
// material, the light rig, the camera and bookmarks, and each object's paint. Paint has one
// owner, PaintController (ADR-020 "Paint source"): Save writes its live documents
// (PaintController::document), Open hands a project's documents to it
// (PaintController::adoptDocument), and New, Open and Import clear it by replacing the
// scene (PaintController follows VulkanViewport::sceneChanged). This controller keeps no
// paint of its own.
//
// Modified: the edit history has moved from its saved state, or a material, the light rig
// or an object's visibility differs from what was saved or opened. The window title shows
// the project's name with Qt's "[*]" mark. New, Open, closing the window and the recent
// list ask first when there are unsaved changes (Save / Don't Save / Cancel).
//
// Scene replacement waits for the jobs that write the scene (the M2 B2 rule, MainWindow::
// sceneChangeRefused): New and Open are refused while a stroke (sculpt or paint), a level
// or paint layer command, an undo or a redo is in flight, and so is Save (it reads the
// meshes and the paint). Opening and saving run on
// a worker with a progress dialog (background_job.h); the dialog is window-modal, so no
// command or stroke starts meanwhile, and the save also holds the viewport's mesh lock.

#include "core/material/light_rig.h"
#include "core/material/material.h"
#include "io/project/project.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <vector>

class QMenu;
class QWidget;

namespace cumadh::paint {
class PaintDocument;
}

namespace cumadh::app {

class BackgroundJob;
class LevelController;
class LightingController;
class MaterialController;
class PaintController;
class VulkanViewport;

class ProjectController final : public QObject {
    Q_OBJECT

  public:
    // `refusal` says why the scene may not change now (empty: it may).
    ProjectController(QWidget* window, VulkanViewport* viewport, LevelController* levels,
                      MaterialController* materials, LightingController* lighting,
                      std::function<QString()> refusal);

    // ---- Commands (File menu) ----
    void newProject();
    void openWithDialog();
    // Saves to the current file, or asks for one. Returns false if nothing was started.
    bool save();
    bool saveAs();

    // ---- Without dialogs (the smoke test, the recent list) ----
    // Starts opening `path`; opened() reports the result.
    void open(const QString& path);
    // Starts saving to `path`; saved() reports the result.
    void saveTo(const QString& path);
    // A new empty scene, without asking.
    bool replaceWithEmpty(QString* error);
    // Takes the scene as it is now for its unchanged state, as Open does for a file, keeping
    // its name and having no file (Save goes to Save As). For the tutorial scene (ADR-030):
    // a scene the user has not touched is not offered a save on quit and is not autosaved;
    // the first edit marks it modified.
    void markUnmodified();
    // Crash recovery (ADR-028): starts opening a scene's autosaves, `paths` newest first, as
    // an unsaved scene called "<name> (recovered)", with no file (Save goes to Save As) and
    // marked modified; not added to Open Recent. A copy that cannot be read (torn by a crash)
    // gives way to the next older one (review F1). opened() reports the result.
    void openRecovered(const QStringList& paths, const QString& name);

    // What Save would write now, read on the UI thread (autosave, ADR-028): the scene, its
    // settings and its live paint documents, which `keep` keeps alive. Read the meshes and
    // the paint under the viewport's mesh lock.
    struct SaveRequest {
        std::shared_ptr<Scene> scene; // null: no scene
        io::ProjectSave save;
        std::shared_ptr<const void> keep;
    };
    SaveRequest saveRequest() const;

    bool busy() const { return m_job != nullptr; }
    bool isModified() const;
    QString currentPath() const { return m_path; }
    // The name the title shows: the file's, or the untitled scene's.
    QString displayName() const;
    QStringList recentFiles() const;
    void clearRecentFiles();

    // Asks whether to save unsaved changes. True: go on (saved, discarded or nothing to
    // save); false: stay. A save chosen here runs in the background, so this returns false
    // and `then` runs once it has succeeded.
    bool maybeSave(std::function<void()> then);

    // The owner of the scene's paint, which Save writes and Open fills (see above). Set
    // once by the main window; without it projects are saved and opened without paint.
    void setPaint(PaintController* paint) { m_paint = paint; }

    // Fills `menu` with the recent files (keyboard-numbered) and Clear Recent Files.
    void fillRecentMenu(QMenu* menu);

    // Waits for an open or save in flight (the window's shutdown, ADR-011).
    void shutDown();

  signals:
    void opened(bool ok, const QString& message);
    void saved(bool ok, const QString& message);
    void message(const QString& text);
    void stateChanged(); // the path, the modified state or busy() changed

  public:
    // Updates the title and stateChanged() from the current state.
    void refresh();

  private:
    struct Saved {
        std::vector<Material> materials;
        LightRig lights;
        std::vector<bool> visible;
    };
    Saved snapshot() const;
    void sceneReplaced();
    void addRecent(const QString& path);
    void setPath(const QString& path);
    QString refusedBecause() const;
    // open() and openRecovered(): the first of `paths` that reads is opened; `recoveredName`
    // empty for an ordinary open (one path).
    void startOpen(const QStringList& paths, const QString& recoveredName);
    // A file that did not open: a message box titled "Could not open project" saying what
    // happened in plain words, with `technical` (the reader's reason) under Details.
    void showOpenFailure(const QString& fileName, const QString& technical);
    // A file that is not there (moved, deleted, a drive not connected; QA 2026-10: it was
    // reported as damaged): a box saying Cumadh cannot find it, which for a file in Open
    // Recent offers to remove it from the list.
    void showMissingFile(const QString& path);
    void removeRecent(const QString& path);
    // Gives each loaded object's paint to PaintController; empty, or why it could not.
    QString adoptPaint(std::vector<std::unique_ptr<paint::PaintDocument>>& documents);

    QWidget* m_window;
    VulkanViewport* m_viewport;
    LevelController* m_levels;
    MaterialController* m_materials;
    LightingController* m_lighting;
    std::function<QString()> m_refusal;
    PaintController* m_paint = nullptr;

    QString m_path;
    QString m_untitledName;
    Saved m_saved;
    QPointer<BackgroundJob> m_job;
    bool m_replacing = false; // our own setScene: keep the path
    bool m_recovered = false; // a recovered autosave, unsaved until saved to a file
};

} // namespace cumadh::app
