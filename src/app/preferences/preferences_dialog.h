#pragma once

// The Preferences dialog (MUDBOX_PARITY §1: tabs mirroring Mudbox's). M1 has three:
//   Interface: navigation scheme, tumble on object, wheel zoom target (§2)
//   Hotkeys:   the remap table (hotkey_page.h, §8)
//   Tablet:    the Windows tablet API (platform/tablet_api.h); pressure curves in M2
// More tabs (General, Viewport, Sculpt, Paint, Bookmarks) arrive with the milestones
// that give them settings.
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
                      platform::TabletApi tabletApi, QWidget* parent = nullptr);

    input::HotkeyMap hotkeys() const;
    NavigationPreferences navigation() const;
    platform::TabletApi tabletApi() const;

    // Refuses to close while two commands share a shortcut (neither would work).
    void accept() override;

  private:
    QWidget* createTabletPage(platform::TabletApi tabletApi);
    void schemeChanged();

    std::vector<input::NavigationScheme> m_schemes;
    QComboBox* m_scheme = nullptr;
    QLabel* m_schemeSummary = nullptr;
    QCheckBox* m_tumbleOnObject = nullptr;
    QCheckBox* m_wheelTowardCursor = nullptr;
    HotkeyPage* m_hotkeys = nullptr;
    QComboBox* m_tabletApi = nullptr; // null where the OS offers no choice
};

} // namespace cre::app
