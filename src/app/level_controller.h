#pragma once

// The subdivision level commands (MUDBOX_PARITY §7 Levels, §8 Page Up/Down and Shift+D,
// §11 Mesh menu "Add level, Delete level"): add a level, step up and down, delete the
// highest level, delete the lower levels.
//
// Which object: the one current in the Objects panel (its highlighted row), or the
// first object if the panel has no current row. Cré has no object selection yet; when
// M3 brings it, the selected object replaces the panel's current row.
//
// Threads (ARCHITECTURE §7, ADR-006): building a level and re-smoothing stale levels
// run on a worker thread, so the window stays responsive; uploading a level runs on the
// render thread (VulkanViewport::showLevel). While either runs the controller is busy
// and refuses further level commands (the Mesh menu's actions are disabled). Only one
// thread writes an object's levels at a time: the worker writes only levels above the
// shown one and the BVH of the level about to be shown (MultiresMesh::prepareLevel),
// which nothing else reads, and appending the new level happens back on the UI thread.
// The level's BVH is built before its upload because the GPU buffers take its vertex
// order (ADR-009).
//
// Memory (PRD M2 "max level guard with memory estimate"): a level is added only if the
// estimate (MultiresMesh::fitsBudget: the RAM held now, the new level and the build's
// transient peak; the new level's GPU buffers) fits the budget. The budget is
// automatic, three quarters of physical RAM and of the GPU's largest device-local
// heap, unless preferences.ini sets multires/memoryBudgetMiB or multires/gpuBudgetMiB.
// A refusal says what the level would need.

#include "core/multires/memory_estimate.h"

#include <QObject>
#include <QString>

#include <cstddef>
#include <functional>
#include <optional>

class QThread;
class QWidget;

namespace cre {
class MultiresMesh;
}

namespace cre::app {

class ObjectsDock;
class VulkanViewport;

class LevelController final : public QObject {
    Q_OBJECT

  public:
    LevelController(VulkanViewport* viewport, ObjectsDock* objects, QWidget* dialogParent);
    // Waits for a level that is still being built (closing the window during a long
    // build waits for it: OpenSubdiv cannot be interrupted).
    ~LevelController() override;

    // The object the commands act on (see above), if the scene has any.
    std::optional<std::size_t> targetObject() const;
    bool busy() const { return m_busy; }

    // "Mesh: level 2 of 0-4" for the target object, for the status bar and panel.
    QString indicatorText() const;

    void addLevel();
    void stepUp();
    void stepDown();
    // Deleting throws sculpted detail away and there is no undo yet (M2 undo slice), so
    // the menu commands ask first; `confirm` false skips the question (smoke tests).
    void deleteHighestLevel(bool confirm = true);
    void deleteLowerLevels(bool confirm = true);

    // Changes the target object's active level with `edit` (which gets the mesh and the
    // active level's index) and shows the result. A stand-in for the brushes until the
    // stroke pipeline exists; `cre --smoke-multires` sculpts with it. False if busy or
    // there is no object.
    bool editActiveLevel(const std::function<void(MultiresMesh& mesh, std::size_t level)>& edit);

    // The budget adding a level must fit (see above).
    MemoryBudget budget() const;
    // Replaces the automatic/preferences budget (smoke tests); nullopt restores it.
    void setBudgetOverride(std::optional<MemoryBudget> budget) { m_budgetOverride = budget; }

  signals:
    // The target object's levels or active level may have changed.
    void levelsChanged();
    void busyChanged(bool busy);
    // A short report for the status bar: done, refused, or failed and why.
    void message(const QString& text);
    // Adding a level was refused by the memory budget (also shown in a message box).
    void refused(const QString& text);

  private:
    // Runs `work` on a worker thread; `then` gets its error (empty on success) back on
    // the UI thread. The controller is busy from here until `then` returns.
    void runInBackground(std::function<QString()> work, std::function<void(const QString& error)> then);
    // Uploads and switches to `level` of object `index` (building its BVH on the worker
    // first if it has none); `then` runs after, on success.
    void show(std::size_t index, std::size_t level, std::function<void()> then = nullptr);
    void upload(std::size_t index, std::size_t level, std::function<void()> then);
    MultiresMesh* targetMesh(std::size_t* index) const;
    QString objectName(std::size_t index) const;
    bool confirm(const QString& question) const;
    void setBusy(bool busy);
    void fail(const QString& text);

    VulkanViewport* m_viewport;
    ObjectsDock* m_objects;
    QWidget* m_dialogParent;
    QThread* m_worker = nullptr;
    bool m_busy = false;
    std::optional<MemoryBudget> m_budgetOverride;
};

} // namespace cre::app
