#pragma once

// The Preferences dialog (MUDBOX_PARITY §1: tabs mirroring Mudbox's):
//   General:   autosave on or off and its interval (PRD M6, ADR-028; a Cré extension)
//   Interface: navigation scheme, tumble on object, wheel zoom target (§2)
//   Hotkeys:   the remap table (hotkey_page.h, §8)
//   Tablet:    the Windows tablet API (platform/tablet_api.h); pressure curves in M2
// More tabs (Viewport, Sculpt, Paint, Bookmarks) arrive with the milestones that give
// them settings.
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
class QSpinBox;

namespace cre::app {

class HotkeyPage;

class PreferencesDialog final : public QDialog {
    Q_OBJECT

  public:
    PreferencesDialog(const input::HotkeyMap& hotkeys, const QList<QAction*>& actions,
                      const NavigationPreferences& navigation, std::vector<input::NavigationScheme> schemes,
                      platform::TabletApi tabletApi, const AutosavePreferences& autosave,
                      QWidget* parent = nullptr);

    input::HotkeyMap hotkeys() const;
    NavigationPreferences navigation() const;
    platform::TabletApi tabletApi() const;
    AutosavePreferences autosave() const;

    // Refuses to close while two commands share a shortcut (neither would work).
    void accept() override;

  private:
    QWidget* createGeneralPage(const AutosavePreferences& autosave);
    QWidget* createTabletPage(platform::TabletApi tabletApi);
    void schemeChanged();

    std::vector<input::NavigationScheme> m_schemes;
    QComboBox* m_scheme = nullptr;
    QLabel* m_schemeSummary = nullptr;
    QCheckBox* m_tumbleOnObject = nullptr;
    QCheckBox* m_wheelTowardCursor = nullptr;
    HotkeyPage* m_hotkeys = nullptr;
    QComboBox* m_tabletApi = nullptr; // null where the OS offers no choice
    QCheckBox* m_autosave = nullptr;
    QSpinBox* m_autosaveMinutes = nullptr;
};

} // namespace cre::app
