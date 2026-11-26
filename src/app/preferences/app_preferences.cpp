#include "app/preferences/app_preferences.h"

#include "app/qt_paths.h"
#include "core/json/json.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <string>

namespace cumadh::app {
namespace {

const QString kSchemeKey = QStringLiteral("navigation/scheme");
const QString kTumbleOnObjectKey = QStringLiteral("navigation/tumbleOnObject");
const QString kWheelTowardCursorKey = QStringLiteral("navigation/wheelTowardCursor");
const QString kTabletApiKey = QStringLiteral("tablet/api");
const QString kCombineObjectsKey = QStringLiteral("import/combineObjects");
const QString kMemoryBudgetKey = QStringLiteral("multires/memoryBudgetMiB");
const QString kGpuBudgetKey = QStringLiteral("multires/gpuBudgetMiB");
const QString kAutosaveEnabledKey = QStringLiteral("autosave/enabled");
const QString kAutosaveMinutesKey = QStringLiteral("autosave/minutes");
const QString kThemeKey = QStringLiteral("interface/theme");
const QString kLengthUnitKey = QStringLiteral("interface/lengthUnit");

QSettings openSettings() {
    return QSettings(configDirectory() + QStringLiteral("/preferences.ini"), QSettings::IniFormat);
}

QString& profileDirectory() {
    static QString directory;
    return directory;
}

QString created(const QString& directory) {
    QDir().mkpath(directory);
    return directory;
}

} // namespace

void setProfileDirectory(const QString& directory) { profileDirectory() = QDir(directory).absolutePath(); }

bool hasProfileDirectory() { return !profileDirectory().isEmpty(); }

QString configDirectory() {
    if (hasProfileDirectory()) {
        return created(profileDirectory() + QStringLiteral("/config"));
    }
    return created(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation));
}

QString dataDirectory() {
    if (hasProfileDirectory()) {
        return created(profileDirectory());
    }
    return created(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
}

AutosavePreferences loadAutosavePreferences() {
    const QSettings settings = openSettings();
    AutosavePreferences preferences;
    preferences.enabled = settings.value(kAutosaveEnabledKey, preferences.enabled).toBool();
    preferences.minutes = std::clamp(settings.value(kAutosaveMinutesKey, preferences.minutes).toInt(),
                                     AutosavePreferences::kMinMinutes, AutosavePreferences::kMaxMinutes);
    return preferences;
}

void saveAutosavePreferences(const AutosavePreferences& preferences) {
    QSettings settings = openSettings();
    settings.setValue(kAutosaveEnabledKey, preferences.enabled);
    settings.setValue(kAutosaveMinutesKey, preferences.minutes);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        spdlog::error("Preferences could not be written to {}", settings.fileName().toStdString());
    }
}

DisplayPreferences loadDisplayPreferences() {
    const QSettings settings = openSettings();
    DisplayPreferences preferences;
    preferences.theme = colourThemeFromId(settings.value(kThemeKey).toString());
    preferences.units = lengthUnitFromId(settings.value(kLengthUnitKey).toString());
    return preferences;
}

void saveDisplayPreferences(const DisplayPreferences& preferences) {
    QSettings settings = openSettings();
    settings.setValue(kThemeKey, colourThemeId(preferences.theme));
    settings.setValue(kLengthUnitKey, lengthUnitId(preferences.units));
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        spdlog::error("Preferences could not be written to {}", settings.fileName().toStdString());
    }
}

void applyDisplayPreferences(const DisplayPreferences& preferences) {
    applyColourTheme(preferences.theme);
    LengthUnits::instance().setUnit(preferences.units);
}

NavigationPreferences loadNavigationPreferences() {
    const QSettings settings = openSettings();
    NavigationPreferences preferences;
    preferences.schemeId = settings.value(kSchemeKey, preferences.schemeId).toString();
    preferences.tumbleOnObject = settings.value(kTumbleOnObjectKey, preferences.tumbleOnObject).toBool();
    preferences.wheelTowardCursor =
        settings.value(kWheelTowardCursorKey, preferences.wheelTowardCursor).toBool();
    return preferences;
}

void saveNavigationPreferences(const NavigationPreferences& preferences) {
    QSettings settings = openSettings();
    settings.setValue(kSchemeKey, preferences.schemeId);
    settings.setValue(kTumbleOnObjectKey, preferences.tumbleOnObject);
    settings.setValue(kWheelTowardCursorKey, preferences.wheelTowardCursor);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        spdlog::error("Preferences could not be written to {}", settings.fileName().toStdString());
    }
}

platform::TabletApi loadTabletApi() {
    const QSettings settings = openSettings();
    return platform::tabletApiFromId(settings.value(kTabletApiKey).toString().toStdString());
}

void saveTabletApi(platform::TabletApi api) {
    QSettings settings = openSettings();
    const std::string_view id = platform::tabletApiId(api);
    settings.setValue(kTabletApiKey, QString::fromUtf8(id.data(), static_cast<qsizetype>(id.size())));
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        spdlog::error("Preferences could not be written to {}", settings.fileName().toStdString());
    }
}

bool loadCombineImportedObjects() { return openSettings().value(kCombineObjectsKey, false).toBool(); }

void saveCombineImportedObjects(bool combine) {
    QSettings settings = openSettings();
    settings.setValue(kCombineObjectsKey, combine);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        spdlog::error("Preferences could not be written to {}", settings.fileName().toStdString());
    }
}

MultiresBudgetPreferences loadMultiresBudget() {
    const QSettings settings = openSettings();
    MultiresBudgetPreferences budget;
    budget.memoryMiB = settings.value(kMemoryBudgetKey, 0).toULongLong();
    budget.gpuMiB = settings.value(kGpuBudgetKey, 0).toULongLong();
    return budget;
}

std::vector<input::NavigationScheme> availableSchemes(QStringList* warnings) {
    std::vector<input::NavigationScheme> schemes = input::builtinSchemes();
    const QDir directory(configDirectory() + QStringLiteral("/navigation"));
    const QStringList files = directory.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& name : files) {
        std::string text;
        std::string error;
        std::optional<input::NavigationScheme> scheme;
        if (json::readSettingsFile(toPath(directory.filePath(name)), text, error)) {
            scheme = input::parseNavigationScheme(text, error);
        }
        QString problem;
        if (!scheme) {
            problem = QString::fromStdString(error);
        } else {
            for (const input::NavigationScheme& existing : schemes) {
                if (existing.id == scheme->id) {
                    problem = QCoreApplication::translate("cumadh::app::Preferences",
                                                          "the scheme id \"%1\" is already in use")
                                  .arg(QString::fromStdString(scheme->id));
                }
            }
        }
        if (!problem.isEmpty()) {
            spdlog::warn("Navigation scheme {} skipped: {}", name.toStdString(), problem.toStdString());
            if (warnings != nullptr) {
                warnings->append(name + QStringLiteral(": ") + problem);
            }
            continue;
        }
        schemes.push_back(std::move(*scheme));
    }
    return schemes;
}

const input::NavigationScheme& schemeById(const std::vector<input::NavigationScheme>& schemes,
                                          const QString& id) {
    const std::string wanted = id.toStdString();
    for (const input::NavigationScheme& scheme : schemes) {
        if (scheme.id == wanted) {
            return scheme;
        }
    }
    return schemes.front(); // Maya, always first
}

} // namespace cumadh::app
