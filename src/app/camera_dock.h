#pragma once

// The Camera panel (MUDBOX_PARITY §2): field of view and clipping planes of the
// viewport camera, and the nine camera bookmarks with Store and Recall.
//
// Bookmark keys (`Ctrl+1..9` store, `1..9` recall, §8) are QActions in the hotkey
// system; this panel is the list §2 asks for and a mouse/keyboard alternative to them.

#include <QDockWidget>

class QDoubleSpinBox;
class QListWidget;
class QPushButton;

namespace cre::app {

class VulkanViewport;

class CameraDock final : public QDockWidget {
    Q_OBJECT

  public:
    CameraDock(VulkanViewport* viewport, QWidget* parent);

  private:
    void syncFromCamera();
    void applyToCamera();
    void refreshBookmarks();
    int selectedSlot() const; // 1..9, or 0

    VulkanViewport* m_viewport;
    QDoubleSpinBox* m_fieldOfView = nullptr;
    QDoubleSpinBox* m_nearClip = nullptr;
    QDoubleSpinBox* m_farClip = nullptr;
    QListWidget* m_bookmarks = nullptr;
    QPushButton* m_store = nullptr;
    QPushButton* m_recall = nullptr;
    bool m_syncing = false;
};

} // namespace cre::app
