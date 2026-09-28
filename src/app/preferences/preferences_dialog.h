#pragma once

// The Preferences dialog (MUDBOX_PARITY §1: tabs mirroring Mudbox's). M1 has two:
//   Interface: navigation scheme, tumble on object, wheel zoom target (§2)
//   Hotkeys:   the remap table (hotkey_page.h, §8)
// More tabs (General, Viewport, Sculpt, Paint, Tablet, Bookmarks) arrive with the
// milestones that give them settings.
//
// The dialog edits copies; the caller reads them back after exec() returns Accepted.

#include "app/preferences/app_preferences.h"
#include "core/input/hotkey_map.h"

#include <QDialog>
#include <QList>

#include <vector>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;

namespace cre::app {

class HotkeyPage;

class PreferencesDialog final : public QDialog {
    Q_OBJECT

  public:
    PreferencesDialog(const input::HotkeyMap& hotkeys, const QList<QAction*>& actions,
                      const NavigationPreferences& navigation, std::vector<input::NavigationScheme> schemes,
                      QWidget* parent = nullptr);

    input::HotkeyMap hotkeys() const;
    NavigationPreferences navigation() const;

    // Refuses to close while two commands share a shortcut (neither would work).
    void accept() override;

  private:
    void schemeChanged();

    std::vector<input::NavigationScheme> m_schemes;
    QComboBox* m_scheme = nullptr;
    QLabel* m_schemeSummary = nullptr;
    QCheckBox* m_tumbleOnObject = nullptr;
    QCheckBox* m_wheelTowardCursor = nullptr;
    HotkeyPage* m_hotkeys = nullptr;
};

} // namespace cre::app
