#pragma once

// The Objects panel: the names of the scene's objects, each with a visibility check box
// (MUDBOX_PARITY §11 "Object List: multiple meshes, visibility"), and below them the
// current object's subdivision level (§7). Read-only apart from visibility; lock,
// groups, selection and renaming come with the full Object List (M3). The current row
// is the object the level commands act on (level_controller.h).
//
// Keyboard: Tab reaches the list, the arrow keys move between objects and Space shows
// or hides the current one (the viewport's Space hotkey does not take the key here).

#include <QDockWidget>
#include <QString>

#include <cstddef>
#include <optional>

class QLabel;
class QListWidget;
class QListWidgetItem;

namespace cumadh::app {

class VulkanViewport;

class ObjectsDock final : public QDockWidget {
    Q_OBJECT

  public:
    ObjectsDock(VulkanViewport* viewport, QWidget* parent);

    QListWidget* list() const { return m_list; }
    QLabel* levelLabel() const { return m_levelLabel; }

    // The object of the current row, if there is one.
    std::optional<std::size_t> currentObject() const;
    // Shows the level indicator's text (LevelController::indicatorText).
    void setLevelText(const QString& text);

  signals:
    void currentObjectChanged();

  private:
    void rebuild();
    void syncVisibility(int index);
    void onItemChanged(QListWidgetItem* item);

    VulkanViewport* m_viewport;
    QListWidget* m_list = nullptr;
    QLabel* m_levelLabel = nullptr;
    bool m_syncing = false;
};

} // namespace cumadh::app
