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
// In a short panel the list keeps room for four rows and the controls below it scroll on
// their own, so the list never scrolls out of view (QA 2026-10: with the whole panel
// scrolled down to the buttons, the list looked empty, or showed only Base while a layer
// was current); the current row is always scrolled into view.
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
class QScrollArea;
class QSlider;
class QSpinBox;

namespace cumadh::app {

class HotkeyManager;
class LayerController;
class LevelController;

class LayersDock final : public QDockWidget {
    Q_OBJECT

  public:
    LayersDock(LayerController* layers, LevelController* levels, QMenu* layersMenu, HotkeyManager* hotkeys,
               QWidget* parent);

    QListWidget* list() const { return m_list; }

    // Rebuilds the list from the layers (not while a command runs).
    void rebuild();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    // Shares the panel's height: the list keeps kMinimumRows rows where it can, the
    // controls take the rest up to their full height.
    void balanceHeights();
    QAction* addCommand(QMenu* menu, HotkeyManager* hotkeys, const char* id, const QString& text,
                        const QString& shortcut, const QString& tip);
    void onItemChanged(QListWidgetItem* item);
    void onCurrentRowChanged(int row);
    void renameCurrent();
    // The id of `row` (kBaseDetail for the Base row).
    uint32_t idOfRow(int row) const;
    void updateControls();
    // Makes the controller's current layer the list's current row, scrolled into view.
    void selectCurrentRow();

    LayerController* m_layers;
    LevelController* m_levels;
    QLabel* m_heading = nullptr;
    QLabel* m_listLabel = nullptr;
    QListWidget* m_list = nullptr;
    QWidget* m_contents = nullptr;           // heading, list and the controls' scroll area
    QWidget* m_controls = nullptr;           // the current layer's controls and the buttons
    QScrollArea* m_controlsScroll = nullptr; // scrolls them in a short panel
    QScrollArea* m_panelScroll = nullptr;    // scrolls everything in a very short one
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

} // namespace cumadh::app
