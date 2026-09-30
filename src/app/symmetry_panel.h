#pragma once

// The Mirror section of the Sculpt Tools panel and the Sculpt menu's Mirror submenu
// (MUDBOX_PARITY §3 common property "Mirror (Off/X/Y/Z/Local/Tangent/Topological)",
// §8 "X / Y / Z mirror axis toggles"; symmetry_controller.h).
//
// The submenu holds one checkable command per Mirror choice (World X, Y and Z have the
// §8 default keys X, Y and Z and toggle: pressing X again turns the mirror off) and the
// Find / Pick Centre Edge commands; all are registered with the hotkey system, so every
// key is remappable. The panel has the same choice as a list, buttons showing the two
// centre-edge commands, and a keyboard-readable status line. Every control is a Tab
// stop with an accessible name.

#include <QWidget>

class QComboBox;
class QLabel;
class QMenu;

namespace cre::app {

class HotkeyManager;
class SymmetryController;

class SymmetryPanel final : public QWidget {
    Q_OBJECT

  public:
    // Adds the Mirror submenu to `sculptMenu` and builds the panel.
    SymmetryPanel(SymmetryController* symmetry, QMenu* sculptMenu, HotkeyManager* hotkeys, QWidget* parent);

    QComboBox* choiceBox() const { return m_choice; }
    QLabel* statusLabel() const { return m_status; }

  private:
    void sync();

    SymmetryController* m_symmetry;
    QComboBox* m_choice = nullptr;
    QLabel* m_status = nullptr;
};

} // namespace cre::app
