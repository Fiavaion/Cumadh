#pragma once

// Persisted application preferences and where they live.
//
// Files are in the per-user configuration directory Qt reports for this platform
// (QStandardPaths::AppConfigLocation: %LOCALAPPDATA%\Cumadh on Windows, ~/Library/
// Preferences/Cumadh on macOS, ~/.config/Cumadh on Linux):
//   preferences.ini   these settings (QSettings, INI format)
//   hotkeys.json      the hotkey map (app/hotkeys.h)
//   navigation/*.json extra navigation schemes (core/input/navigation_scheme.h)
// What Cumadh keeps for itself (the log, autosaves, session markers, crash dumps; ADR-028) is
// in the local data directory (QStandardPaths::AppLocalDataLocation: %LOCALAPPDATA%\Cumadh
// on Windows). `cumadh --profile <dir>` moves both into <dir> (the configuration into
// <dir>/config), so tests and manual checks never touch the user's.

#include "app/colour_theme.h"
#include "app/length_units.h"
#include "core/input/navigation_scheme.h"
#include "platform/tablet_api.h"

#include <QString>
#include <QStringList>

#include <cstdint>
#include <vector>

namespace cumadh::app {

// Puts the configuration and data directories under `directory` for this process
// (cumadh --profile). Call before anything reads them.
void setProfileDirectory(const QString& directory);
bool hasProfileDirectory();

// The per-user configuration directory (created on first use).
QString configDirectory();
// The per-user local data directory (created on first use).
QString dataDirectory();

// Autosave (PRD M6, ADR-028; a Cumadh extension, Mudbox has none): on by default, every five
// minutes. Preferences > General.
struct AutosavePreferences {
    static constexpr int kMinMinutes = 1;
    static constexpr int kMaxMinutes = 60;
    bool enabled = true;
    int minutes = 5;

    friend bool operator==(const AutosavePreferences&, const AutosavePreferences&) = default;
};
AutosavePreferences loadAutosavePreferences();
bool saveAutosavePreferences(const AutosavePreferences& preferences);

// The colour theme and the units lengths are shown in (PRD M6; colour_theme.h,
// length_units.h). Preferences > General.
struct DisplayPreferences {
    ColourTheme theme = ColourTheme::System;
    LengthUnit units = LengthUnit::Centimetres;

    friend bool operator==(const DisplayPreferences&, const DisplayPreferences&) = default;
};
DisplayPreferences loadDisplayPreferences();
bool saveDisplayPreferences(const DisplayPreferences& preferences);
// Applies them to the running application: the theme at once, the units to every length field.
void applyDisplayPreferences(const DisplayPreferences& preferences);

// MUDBOX_PARITY §2 navigation preferences (Preferences > Interface).
struct NavigationPreferences {
    QString schemeId = QString::fromUtf8(input::kDefaultSchemeId.data(), input::kDefaultSchemeId.size());
    bool tumbleOnObject = false;   // §2: a bound click sets the pivot on the surface
    bool wheelTowardCursor = true; // §2: wheel zooms toward the cursor (else the centre)

    friend bool operator==(const NavigationPreferences&, const NavigationPreferences&) = default;
};

NavigationPreferences loadNavigationPreferences();
bool saveNavigationPreferences(const NavigationPreferences& preferences);

// MUDBOX_PARITY §1 Tablet preferences (RESEARCH §3.8): which tablet API Qt uses on
// Windows (platform/tablet_api.h). Applied at start-up and when Preferences change it.
platform::TabletApi loadTabletApi();
bool saveTabletApi(platform::TabletApi api);

// The import options last chosen in File > Import (MUDBOX_PARITY §12 import options):
// whether a multi-object file is combined into one mesh. Off unless the user chose it.
bool loadCombineImportedObjects();
bool saveCombineImportedObjects(bool combine);

// The memory budget for adding subdivision levels (level_controller.h), in MiB; 0 means
// automatic. Set by hand in preferences.ini (multires/memoryBudgetMiB, gpuBudgetMiB)
// until Preferences shows it.
struct MultiresBudgetPreferences {
    uint64_t memoryMiB = 0;
    uint64_t gpuMiB = 0;
};
MultiresBudgetPreferences loadMultiresBudget();

// The builtin schemes (Maya first) followed by valid files from <config>/navigation.
// A user file whose id matches an earlier scheme is skipped, so Maya cannot be
// replaced or removed (PRD D8). Problems with user files are appended to `warnings`.
std::vector<input::NavigationScheme> availableSchemes(QStringList* warnings);

// The scheme with `id`, or the default (Maya) if there is none.
const input::NavigationScheme& schemeById(const std::vector<input::NavigationScheme>& schemes,
                                          const QString& id);

} // namespace cumadh::app
