#pragma once

// The Paint Layers panel (MUDBOX_PARITY §7 "Paint layers: same panel, per channel; blend
// modes: Normal, Multiply, Screen, Overlay, Add, Subtract, Darken, Lighten, Hard Light,
// Soft Light, Difference"; §9 "Layer stack per channel"; PRD M4 "paint layers with blend
// modes and opacity") and the Paint menu's layer commands, each registered with the
// hotkey system (no default keys).
//
// The list shows the target object's layers of the Paint Tools panel's channel, top layer
// first; each row has a visibility check box (Space toggles it) and says in words its
// opacity, blend mode and whether it is locked, so no state is told by colour alone.
// Below the list: the current layer's Visible and Locked check boxes, its opacity (0-100,
// applied when released or entered), its blend mode, and the command buttons. A channel
// that is not set up says so, with the button that sets it up. Strokes paint the current
// layer. While a command runs the panel waits (disabled), as the Layers panel does.

#include <QDockWidget>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QSlider;
class QSpinBox;

namespace cumadh::app {

class HotkeyManager;
class LevelController;
class PaintController;

class PaintLayersDock final : public QDockWidget {
    Q_OBJECT

  public:
    PaintLayersDock(PaintController* paint, LevelController* levels, QMenu* paintMenu, HotkeyManager* hotkeys,
                    QAction* setUpChannel, QWidget* parent);

    QListWidget* list() const { return m_list; }
    QComboBox* blendBox() const { return m_blend; }
    QAction* newLayerAction() const { return m_new; }

    // Rebuilds the list from the layers (not while a command runs).
    void rebuild();

  private:
    QAction* addCommand(QMenu* menu, HotkeyManager* hotkeys, const char* id, const QString& text,
                        const QString& tip);
    void updateControls();
    void renameCurrent();

    PaintController* m_paint;
    LevelController* m_levels;
    QLabel* m_heading = nullptr;
    QListWidget* m_list = nullptr;
    QCheckBox* m_visible = nullptr;
    QCheckBox* m_locked = nullptr;
    QSlider* m_opacitySlider = nullptr;
    QSpinBox* m_opacitySpin = nullptr;
    QComboBox* m_blend = nullptr;
    QAction* m_setUp = nullptr;
    QAction* m_new = nullptr;
    QAction* m_duplicate = nullptr;
    QAction* m_delete = nullptr;
    QAction* m_mergeDown = nullptr;
    QAction* m_moveUp = nullptr;
    QAction* m_moveDown = nullptr;
    QAction* m_rename = nullptr;
    bool m_syncing = false;
};

} // namespace cumadh::app
