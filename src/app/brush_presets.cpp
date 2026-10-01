#include "app/brush_presets.h"

#include "app/qt_paths.h"
#include "core/scene/scene.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

#include <algorithm>
#include <string>
#include <utility>

namespace cre::app {
namespace {

// The file names saveBrushLibrary gives `library`'s presets, in order (the same
// allocation it makes).
QStringList presetFiles(const sculpt::BrushLibrary& library) {
    NameAllocator stems;
    QStringList files;
    for (const sculpt::BrushPreset& preset : library.presets) {
        files << QString::fromStdString(stems.allocate(sculpt::presetFileStem(preset.name)) + ".json");
    }
    return files;
}

} // namespace

BrushPresets::BrushPresets(QString folder, QObject* parent)
    : QObject(parent), m_folder(std::move(folder)), m_defaults(sculpt::defaultBrushLibrary()) {}

QString BrushPresets::defaultFolder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation))
        .filePath(QStringLiteral("brushes"));
}

bool BrushPresets::load(QString* error) {
    m_user = {};
    m_warnings.clear();
    bool ok = true;
    if (QFileInfo::exists(QDir(m_folder).filePath(QStringLiteral("index.json")))) {
        std::string message;
        std::optional<sculpt::BrushLibraryLoad> loaded = sculpt::loadBrushLibrary(toPath(m_folder), message);
        if (loaded) {
            for (sculpt::BrushPreset& preset : loaded->library.presets) {
                preset.name = uniqueName(preset.name); // a user file may use a default name
                m_user.presets.push_back(std::move(preset));
            }
            for (const std::string& warning : loaded->warnings) {
                m_warnings << QString::fromStdString(warning);
            }
        } else {
            ok = false;
            if (error != nullptr) {
                *error = QString::fromStdString(message);
            }
        }
    }
    emit changed();
    return ok;
}

const sculpt::BrushPreset* BrushPresets::find(const QString& name) const {
    const std::string key = name.toStdString();
    if (const sculpt::BrushPreset* preset = m_defaults.find(key)) {
        return preset;
    }
    return m_user.find(key);
}

bool BrushPresets::isUser(const QString& name) const { return m_user.find(name.toStdString()) != nullptr; }

std::string BrushPresets::uniqueName(const std::string& wanted) const {
    sculpt::BrushLibrary all = m_defaults;
    all.presets.insert(all.presets.end(), m_user.presets.begin(), m_user.presets.end());
    sculpt::BrushPreset probe;
    probe.name = wanted.empty() ? std::string("Preset") : wanted;
    return all.add(std::move(probe));
}

std::optional<QString> BrushPresets::save(sculpt::BrushPreset preset, const QString& name, QString* error) {
    const sculpt::BrushLibrary previous = m_user;
    preset.name = uniqueName(name.trimmed().toStdString());
    const QString given = QString::fromStdString(preset.name);
    m_user.presets.push_back(std::move(preset));
    if (!write(previous, error)) {
        m_user = previous;
        return std::nullopt;
    }
    emit changed();
    return given;
}

bool BrushPresets::remove(const QString& name, QString* error) {
    const sculpt::BrushLibrary previous = m_user;
    const std::string key = name.toStdString();
    const auto found = std::find_if(m_user.presets.begin(), m_user.presets.end(),
                                    [&key](const sculpt::BrushPreset& preset) { return preset.name == key; });
    if (found == m_user.presets.end()) {
        if (error != nullptr) {
            *error = tr("“%1” is not one of your presets (the default presets cannot be deleted).").arg(name);
        }
        return false;
    }
    m_user.presets.erase(found);
    if (!write(previous, error)) {
        m_user = previous;
        return false;
    }
    emit changed();
    return true;
}

bool BrushPresets::write(const sculpt::BrushLibrary& previous, QString* error) {
    // The files of the old library go first: the names saveBrushLibrary gives may shift
    // when a preset is removed, and a file it no longer lists would stay behind.
    const QDir folder(m_folder);
    for (const QString& file : presetFiles(previous)) {
        QFile::remove(folder.filePath(file));
    }
    std::string message;
    if (!sculpt::saveBrushLibrary(m_user, toPath(m_folder), message)) {
        if (error != nullptr) {
            *error = QString::fromStdString(message);
        }
        std::string ignored;
        sculpt::saveBrushLibrary(previous, toPath(m_folder), ignored); // put the old files back
        return false;
    }
    return true;
}

bool BrushPresets::exportPreset(const QString& name, const QString& file, QString* error) const {
    const sculpt::BrushPreset* preset = find(name);
    std::string message = "no such preset";
    if (preset == nullptr || !sculpt::exportBrushPreset(*preset, toPath(file), message)) {
        if (error != nullptr) {
            *error = QString::fromStdString(message);
        }
        return false;
    }
    return true;
}

std::optional<QString> BrushPresets::importPreset(const QString& file, QString* error) {
    std::string message;
    std::optional<sculpt::BrushPreset> preset = sculpt::readBrushPresetFile(toPath(file), message);
    if (!preset) {
        if (error != nullptr) {
            *error =
                QStringLiteral("%1: %2").arg(QFileInfo(file).fileName(), QString::fromStdString(message));
        }
        return std::nullopt;
    }
    const QString name = QString::fromStdString(preset->name);
    return save(std::move(*preset), name, error);
}

} // namespace cre::app
