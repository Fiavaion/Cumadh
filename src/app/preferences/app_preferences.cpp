#include "app/preferences/app_preferences.h"

#include "app/qt_paths.h"
#include "core/json/json.h"

#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>

#include <spdlog/spdlog.h>

#include <string>

namespace cre::app {
namespace {

const QString kSchemeKey = QStringLiteral("navigation/scheme");
const QString kTumbleOnObjectKey = QStringLiteral("navigation/tumbleOnObject");
const QString kWheelTowardCursorKey = QStringLiteral("navigation/wheelTowardCursor");
const QString kTabletApiKey = QStringLiteral("tablet/api");
const QString kCombineObjectsKey = QStringLiteral("import/combineObjects");
const QString kMemoryBudgetKey = QStringLiteral("multires/memoryBudgetMiB");
const QString kGpuBudgetKey = QStringLiteral("multires/gpuBudgetMiB");

QSettings openSettings() {
    return QSettings(configDirectory() + QStringLiteral("/preferences.ini"), QSettings::IniFormat);
}

} // namespace

QString configDirectory() {
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(directory);
    return directory;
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
                    problem = QCoreApplication::translate("cre::app::Preferences",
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

} // namespace cre::app
