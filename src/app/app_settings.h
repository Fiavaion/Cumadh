#pragma once

// The preferences file for small remembered choices (recent projects, the last export file
// and map folder): the same preferences.ini as app_preferences.h, so scripted runs, which
// move the configuration folder to Qt's test location, never touch the user's.

#include "app/preferences/app_preferences.h"

#include <QSettings>

namespace cumadh::app {

inline QSettings appSettings() {
    return QSettings(configDirectory() + QStringLiteral("/preferences.ini"), QSettings::IniFormat);
}

} // namespace cumadh::app
