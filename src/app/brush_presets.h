#pragma once

// Brush presets in the app (PRD M3 "Brush presets: save/load/export as JSON; default
// library matching Mudbox names"; sculpt/brush_library.h for the files).
//
// Two libraries: the default one (sculpt::defaultBrushLibrary, the 17 brushes under
// their MUDBOX_PARITY §3 names), which is built in and read-only, and the user's, kept
// in <config>/brushes (configDirectory(), app_preferences.h: the profile's with --profile,
// Qt's test locations in scripted runs) as a cumadh-brush-library folder, written after every change. Names
// are unique across both: saving or importing a preset named like one already there gives it the Object
// List's "_02" suffix (sculpt::BrushLibrary::add).
//
// Loading a preset is the StrokeController's (applyPreset); this class only keeps them.

#include "sculpt/brush_library.h"
#include "sculpt/brush_preset.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace cumadh::app {

class BrushPresets final : public QObject {
    Q_OBJECT

  public:
    // `folder`: the user library's folder (created on the first save).
    BrushPresets(QString folder, QObject* parent);

    // <config>/brushes.
    static QString defaultFolder();

    // (Re)reads the user library. A folder without a library is an empty one. False
    // (keeping no user presets) if its index cannot be read; skipped files are warnings.
    bool load(QString* error);
    const QStringList& warnings() const { return m_warnings; }
    const QString& folder() const { return m_folder; }

    const sculpt::BrushLibrary& defaults() const { return m_defaults; }
    const sculpt::BrushLibrary& user() const { return m_user; }
    // The preset called `name`, default or user, or null.
    const sculpt::BrushPreset* find(const QString& name) const;
    bool isUser(const QString& name) const;

    // Adds `preset` to the user library as `name` (renamed if taken) and saves it.
    // Returns the name it was given.
    std::optional<QString> save(sculpt::BrushPreset preset, const QString& name, QString* error);
    // Deletes a user preset (default presets cannot be deleted) and its file.
    bool remove(const QString& name, QString* error);
    // Writes one preset (default or user) to `file`.
    bool exportPreset(const QString& name, const QString& file, QString* error) const;
    // Reads a preset file (version 1 or 2) into the user library and saves it; returns
    // the name it was given.
    std::optional<QString> importPreset(const QString& file, QString* error);

  signals:
    void changed();

  private:
    std::string uniqueName(const std::string& wanted) const;
    bool write(const sculpt::BrushLibrary& previous, QString* error);

    QString m_folder;
    sculpt::BrushLibrary m_defaults;
    sculpt::BrushLibrary m_user;
    QStringList m_warnings;
};

} // namespace cumadh::app
