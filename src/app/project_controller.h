#pragma once

// File > New, Open, Save, Save As and Open Recent for .cre projects (MUDBOX_PARITY §1
// File menu, §8 Ctrl+N / Ctrl+O / Ctrl+S; PRD D11, M4 "Paint layers survive .cre save/load
// bit-exactly"; ADR-020).
//
// What a project holds: the scene (objects, levels, sculpt layers, freeze), each object's
// material, the light rig, the camera and bookmarks, and each object's paint. Until the
// paint panels own paint documents, this controller keeps the ones a project brought
// (paint(i)), so saving the project again keeps them; setPaintSource() hands that job to
// the paint side when it exists.
//
// Modified: the edit history has moved from its saved state, or a material, the light rig
// or an object's visibility differs from what was saved or opened. The window title shows
// the project's name with Qt's "[*]" mark. New, Open, closing the window and the recent
// list ask first when there are unsaved changes (Save / Don't Save / Cancel).
//
// Scene replacement waits for the jobs that write the scene (the M2 B2 rule, MainWindow::
// sceneChangeRefused): New and Open are refused while a stroke, a level command, an undo
// or a redo is in flight, and so is Save (it reads the meshes). Opening and saving run on
// a worker with a progress dialog (background_job.h); the dialog is window-modal, so no
// command or stroke starts meanwhile, and the save also holds the viewport's mesh lock.

#include "core/material/light_rig.h"
#include "core/material/material.h"
#include "paint/channel_stack.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <vector>

class QMenu;
class QWidget;

namespace cre::app {

class BackgroundJob;
class LevelController;
class LightingController;
class MaterialController;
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

    bool busy() const { return m_job != nullptr; }
    bool isModified() const;
    QString currentPath() const { return m_path; }
    QStringList recentFiles() const;
    void clearRecentFiles();

    // Asks whether to save unsaved changes. True: go on (saved, discarded or nothing to
    // save); false: stay. A save chosen here runs in the background, so this returns false
    // and `then` runs once it has succeeded.
    bool maybeSave(std::function<void()> then);

    // The paint of object `index` that a project brought, or null.
    std::shared_ptr<paint::PaintDocument> paint(std::size_t index) const;
    // Where Save takes each object's paint from instead (null: the documents above).
    void setPaintSource(std::function<std::vector<const paint::PaintDocument*>()> source) {
        m_paintSource = std::move(source);
    }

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

    QWidget* m_window;
    VulkanViewport* m_viewport;
    LevelController* m_levels;
    MaterialController* m_materials;
    LightingController* m_lighting;
    std::function<QString()> m_refusal;
    std::function<std::vector<const paint::PaintDocument*>()> m_paintSource;

    QString m_path;
    QString m_untitledName;
    Saved m_saved;
    std::vector<std::shared_ptr<paint::PaintDocument>> m_paint;
    QPointer<BackgroundJob> m_job;
    bool m_replacing = false; // our own setScene: keep the path and the paint
};

} // namespace cre::app
