#pragma once

// The Camera panel (MUDBOX_PARITY §2): field of view and clipping planes of the
// viewport camera, and the nine camera bookmarks with Store and Recall.
//
// Bookmark keys (`Ctrl+1..9` store, `1..9` recall, §8) are QActions in the hotkey
// system; this panel is the list §2 asks for and a mouse/keyboard alternative to them.

#include "core/scene/camera.h"

#include <QDockWidget>

#include <functional>

class QDoubleSpinBox;
class QListWidget;
class QPushButton;

namespace cumadh::app {

class LengthSpinBox;
class VulkanViewport;

class CameraDock final : public QDockWidget {
    Q_OBJECT

  public:
    CameraDock(VulkanViewport* viewport, QWidget* parent);

  private:
    void syncFromCamera();
    // Applies an edit from one of the boxes to the viewport camera (not while syncing).
    void applyToCamera(const std::function<void(Camera&)>& change);
    void refreshBookmarks();
    int selectedSlot() const; // 1..9, or 0

    VulkanViewport* m_viewport;
    QDoubleSpinBox* m_fieldOfView = nullptr;
    LengthSpinBox* m_nearClip = nullptr; // world lengths, in the Preferences' units
    LengthSpinBox* m_farClip = nullptr;
    QListWidget* m_bookmarks = nullptr;
    QPushButton* m_store = nullptr;
    QPushButton* m_recall = nullptr;
    bool m_syncing = false;
};

} // namespace cumadh::app
