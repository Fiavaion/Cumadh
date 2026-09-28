#pragma once

// The Objects panel: the names of the scene's objects, each with a visibility check box
// (MUDBOX_PARITY §11 "Object List: multiple meshes, visibility"). Read-only apart from
// visibility; lock, groups, selection and renaming come with the full Object List (M3).
//
// Keyboard: Tab reaches the list, the arrow keys move between objects and Space shows
// or hides the current one (the viewport's Space hotkey does not take the key here).

#include <QDockWidget>

class QListWidget;
class QListWidgetItem;

namespace cre::app {

class VulkanViewport;

class ObjectsDock final : public QDockWidget {
    Q_OBJECT

  public:
    ObjectsDock(VulkanViewport* viewport, QWidget* parent);

    QListWidget* list() const { return m_list; }

  private:
    void rebuild();
    void syncVisibility(int index);
    void onItemChanged(QListWidgetItem* item);

    VulkanViewport* m_viewport;
    QListWidget* m_list = nullptr;
    bool m_syncing = false;
};

} // namespace cre::app
