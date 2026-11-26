#pragma once

// The Preferences dialog (MUDBOX_PARITY §1: tabs mirroring Mudbox's):
//   General:   autosave on or off and its interval (PRD M6, ADR-028; a Cumadh extension), the
//              colour theme and the length units (PRD M6; colour_theme.h, length_units.h)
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

namespace cumadh::app {

class HotkeyPage;

class PreferencesDialog final : public QDialog {
    Q_OBJECT

  public:
    PreferencesDialog(const input::HotkeyMap& hotkeys, const QList<QAction*>& actions,
                      const NavigationPreferences& navigation, std::vector<input::NavigationScheme> schemes,
                      platform::TabletApi tabletApi, const AutosavePreferences& autosave,
                      const DisplayPreferences& display, QWidget* parent = nullptr);

    input::HotkeyMap hotkeys() const;
    NavigationPreferences navigation() const;
    platform::TabletApi tabletApi() const;
    AutosavePreferences autosave() const;
    DisplayPreferences display() const;

    // Refuses to close while two commands share a shortcut (neither would work).
    void accept() override;

  private:
    QWidget* createGeneralPage(const AutosavePreferences& autosave, const DisplayPreferences& display);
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
    QComboBox* m_theme = nullptr;
    QComboBox* m_units = nullptr;
};

} // namespace cumadh::app
