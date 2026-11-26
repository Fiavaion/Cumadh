#include "app/hotkeys.h"

#include "app/preferences/app_preferences.h"
#include "app/qt_paths.h"

#include <QAction>
#include <QFileInfo>
#include <QKeySequence>

#include <spdlog/spdlog.h>

#include <string>
#include <vector>

namespace cumadh::app {

void HotkeyManager::registerAction(QAction* action, const QString& defaultShortcut) {
    const std::string id = action->objectName().toStdString();
    m_map.addAction(id, defaultShortcut.toStdString());
    if (!m_actions.contains(action)) {
        m_actions.append(action);
    }
    action->setShortcut(
        QKeySequence::fromString(QString::fromStdString(m_map.shortcut(id)), QKeySequence::PortableText));
}

void HotkeyManager::setMap(const input::HotkeyMap& map) {
    m_map = map;
    applyToActions();
}

QAction* HotkeyManager::action(const QString& id) const {
    for (QAction* action : m_actions) {
        if (action->objectName() == id) {
            return action;
        }
    }
    return nullptr;
}

void HotkeyManager::applyToActions() {
    for (QAction* action : m_actions) {
        const std::string shortcut = m_map.shortcut(action->objectName().toStdString());
        action->setShortcut(
            QKeySequence::fromString(QString::fromStdString(shortcut), QKeySequence::PortableText));
    }
}

QString HotkeyManager::filePath() { return configDirectory() + QStringLiteral("/hotkeys.json"); }

bool HotkeyManager::load(QString* error) {
    const QString path = filePath();
    if (!QFileInfo::exists(path)) {
        return true; // first run: defaults
    }
    std::string message;
    std::vector<std::string> ignored;
    if (!m_map.load(toPath(path), message, &ignored)) {
        spdlog::warn("Hotkeys not loaded from {}: {}", path.toStdString(), message);
        if (error != nullptr) {
            *error = QString::fromStdString(message);
        }
        return false;
    }
    for (const std::string& id : ignored) {
        spdlog::info("Hotkeys file names an unknown command '{}'; ignored", id);
    }
    // A hand-edited or old file may bind one shortcut to several commands; then none of
    // them would fire. Keep the first binding and clear the rest.
    for (const input::HotkeyConflict& conflict : m_map.clearConflicts()) {
        std::string others;
        for (std::size_t i = 1; i < conflict.actionIds.size(); ++i) {
            others += (i > 1 ? ", " : "") + conflict.actionIds[i];
        }
        spdlog::warn("Hotkeys file binds {} to several commands; kept it for '{}' and cleared it from {}",
                     conflict.shortcut, conflict.actionIds.front(), others);
    }
    applyToActions();
    return true;
}

bool HotkeyManager::save(QString* error) const {
    std::string message;
    if (!m_map.save(toPath(filePath()), message)) {
        spdlog::error("Hotkeys not saved: {}", message);
        if (error != nullptr) {
            *error = QString::fromStdString(message);
        }
        return false;
    }
    return true;
}

QString HotkeyManager::displayName(const QAction* action) {
    QString text = action->text();
    text.replace(QStringLiteral("&&"), QStringLiteral("\x01")); // a literal ampersand
    text.remove(QLatin1Char('&'));
    text.replace(QStringLiteral("\x01"), QStringLiteral("&"));
    return text;
}

} // namespace cumadh::app
