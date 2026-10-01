#pragma once

// The Layers panel (MUDBOX_PARITY §7 "Sculpt layers": New, Duplicate, Delete, Merge Down,
// opacity -100..100, mute, lock, rename, reorder) and the Layers menu with the same
// commands, each registered with the hotkey system (§8: Delete deletes the current layer
// while the panel has focus; the others have no default key).
//
// The list shows the shown level of the target object (layer_controller.h), top layer
// first, and at the bottom a "Base" row: the level's base detail, where strokes go when
// no layer is chosen (ADR-013: Mudbox lists no such row, but choosing it is how
// sculpting "with no layer" is reached from the keyboard, and it makes the stroke target
// always visible). Each layer row has a visibility check box (Space toggles it, as in
// the Objects panel) and says in words whether it is locked and its opacity, so no
// state is shown by colour alone. Below the list the current layer's Visible and Locked
// check boxes, its opacity (slider and spin box, applied when released or entered) and
// the command buttons; a line says where strokes go.
//
// The panel reads the layers only while no layer command runs; meanwhile it is disabled
// and shows what it showed before.

#include <QDockWidget>

class QAction;
class QCheckBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPushButton;
class QSlider;
class QSpinBox;

namespace cre::app {

class HotkeyManager;
class LayerController;
class LevelController;

class LayersDock final : public QDockWidget {
    Q_OBJECT

  public:
    LayersDock(LayerController* layers, LevelController* levels, QMenu* layersMenu, HotkeyManager* hotkeys,
               QWidget* parent);

    QListWidget* list() const { return m_list; }
    QSlider* opacitySlider() const { return m_opacitySlider; }
    QSpinBox* opacitySpin() const { return m_opacitySpin; }
    QCheckBox* visibleBox() const { return m_visible; }
    QCheckBox* lockedBox() const { return m_locked; }
    QLabel* targetLabel() const { return m_target; }

    // Rebuilds the list from the layers (not while a command runs).
    void rebuild();

  private:
    QAction* addCommand(QMenu* menu, HotkeyManager* hotkeys, const char* id, const QString& text,
                        const QString& shortcut, const QString& tip);
    void onItemChanged(QListWidgetItem* item);
    void onCurrentRowChanged(int row);
    void renameCurrent();
    // The id of `row` (kBaseDetail for the Base row).
    uint32_t idOfRow(int row) const;
    void updateControls();

    LayerController* m_layers;
    LevelController* m_levels;
    QLabel* m_heading = nullptr;
    QListWidget* m_list = nullptr;
    QCheckBox* m_visible = nullptr;
    QCheckBox* m_locked = nullptr;
    QSlider* m_opacitySlider = nullptr;
    QSpinBox* m_opacitySpin = nullptr;
    QLabel* m_target = nullptr;
    QAction* m_new = nullptr;
    QAction* m_duplicate = nullptr;
    QAction* m_delete = nullptr;
    QAction* m_mergeDown = nullptr;
    QAction* m_moveUp = nullptr;
    QAction* m_moveDown = nullptr;
    QAction* m_rename = nullptr;
    QAction* m_toggleVisible = nullptr;
    QAction* m_toggleLocked = nullptr;
    bool m_syncing = false;
};

} // namespace cre::app
