#pragma once

// The hotkey system (PRD M1, MUDBOX_PARITY §8): every command is a QAction with a
// stable object name ("view.frameAll") and a default shortcut. The bindings live in a
// Qt-free input::HotkeyMap; this class registers the actions, pushes the map's
// shortcuts onto them, and persists the map to <config>/hotkeys.json.
//
// Widgets never set shortcuts themselves (.claude/rules/accessibility.md): they
// register their actions here, so every hotkey is remappable in Preferences.

#include "core/input/hotkey_map.h"

#include <QList>
#include <QObject>
#include <QString>

class QAction;

namespace cumadh::app {

class HotkeyManager final : public QObject {
    Q_OBJECT

  public:
    explicit HotkeyManager(QObject* parent = nullptr) : QObject(parent) {}

    // Registers `action` under its objectName() with `defaultShortcut` in Qt's
    // portable text ("Ctrl+1", "Num+7", "" for none), and applies it.
    void registerAction(QAction* action, const QString& defaultShortcut);

    const input::HotkeyMap& map() const { return m_map; }
    // Replaces every binding (from Preferences or an import) and applies them.
    void setMap(const input::HotkeyMap& map);

    QAction* action(const QString& id) const;
    const QList<QAction*>& actions() const { return m_actions; } // registration order

    // Applies <config>/hotkeys.json over the defaults. A missing file is not an error.
    // Returns false (with a user-readable `error`) if the file exists but is unusable.
    bool load(QString* error);
    bool save(QString* error) const;
    static QString filePath();

    // The action's menu text without mnemonics ("&Frame All" -> "Frame All").
    static QString displayName(const QAction* action);

  private:
    void applyToActions();

    input::HotkeyMap m_map;
    QList<QAction*> m_actions;
};

} // namespace cumadh::app
