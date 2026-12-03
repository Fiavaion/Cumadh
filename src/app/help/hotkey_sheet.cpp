#include "app/help/hotkey_sheet.h"

#include "app/hotkeys.h"
#include "app/preferences/navigation_text.h"
#include "core/input/hotkey_map.h"
#include "core/input/navigation_scheme.h"

#include <QAction>
#include <QFile>
#include <QList>
#include <QMenu>
#include <QMenuBar>
#include <QStringList>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

// The page is documentation, not interface text: like the rest of docs/user it is English
// (TD-041), so these strings are deliberately not tr().

namespace cumadh::app {
namespace {

// MUDBOX_PARITY §8, row by row: the command that implements each key and Mudbox's default.
struct ParityKey {
    const char* id;
    const char* mudbox; // normalised portable text
};
constexpr ParityKey kParity[] = {
    {"brush.adjustSize", "B"},
    {"brush.adjustStrength", "M"},
    {"view.frameSelected", "F"},
    {"view.frameAll", "A"},
    {"view.wireframe", "W"},
    {"stencil.show", "Q"},
    {"stencil.transform", "S"},
    {"symmetry.worldX", "X"},
    {"symmetry.worldY", "Y"},
    {"symmetry.worldZ", "Z"},
    {"mesh.stepUp", "PgUp"},
    {"mesh.stepDown", "PgDown"},
    {"mesh.addLevel", "Shift+D"},
    {"edit.undo", "Ctrl+Z"},
    {"edit.redo", "Ctrl+Y"},
    {"camera.recallBookmark1", "1"},
    {"camera.recallBookmark2", "2"},
    {"camera.recallBookmark3", "3"},
    {"camera.recallBookmark4", "4"},
    {"camera.recallBookmark5", "5"},
    {"camera.recallBookmark6", "6"},
    {"camera.recallBookmark7", "7"},
    {"camera.recallBookmark8", "8"},
    {"camera.recallBookmark9", "9"},
    {"camera.storeBookmark1", "Ctrl+1"},
    {"camera.storeBookmark2", "Ctrl+2"},
    {"camera.storeBookmark3", "Ctrl+3"},
    {"camera.storeBookmark4", "Ctrl+4"},
    {"camera.storeBookmark5", "Ctrl+5"},
    {"camera.storeBookmark6", "Ctrl+6"},
    {"camera.storeBookmark7", "Ctrl+7"},
    {"camera.storeBookmark8", "Ctrl+8"},
    {"camera.storeBookmark9", "Ctrl+9"},
    {"view.orthographic", "Space"},
    {"view.nextToolTray", "Tab"},
    {"layer.delete", "Delete"},
    {"file.save", "Ctrl+S"},
    {"file.open", "Ctrl+O"},
    {"file.new", "Ctrl+N"},
};

// Commands whose default is the platform's standard key (QKeySequence::StandardKey), which
// differs between systems: the page describes them the same way everywhere, so it is one file.
struct PlatformKey {
    const char* id;
    const char* text;
};
constexpr PlatformKey kPlatformKeys[] = {
    {"file.quit", "`Ctrl+Q` on macOS and Linux; none on Windows, where `Alt+F4` closes the window"},
    {"file.saveAs", "`Ctrl+Shift+S`"},
};

QString code(const QString& text) { return QStringLiteral("`%1`").arg(text); }

QString withoutMnemonic(QString text) {
    text.replace(QStringLiteral("&&"), QStringLiteral("\x01"));
    text.remove(QLatin1Char('&'));
    text.replace(QStringLiteral("\x01"), QStringLiteral("&"));
    text.remove(QChar(0x2026)); // "Save As…" -> "Save As"
    return text.trimmed();
}

// The menus an action sits in, outermost first ("Sculpt", "Mirror Mode"), and the menu bar
// position of the outermost (-1 when the action is in no menu).
struct MenuPlace {
    QStringList path;
    int barIndex = -1;
};

MenuPlace placeOf(const QAction* action) {
    MenuPlace place;
    const QAction* current = action;
    for (int depth = 0; depth < 8; ++depth) {
        const QMenu* menu = nullptr;
        const QMenuBar* bar = nullptr;
        for (QObject* object : current->associatedObjects()) {
            if (auto* m = qobject_cast<const QMenu*>(object); m != nullptr && menu == nullptr) {
                menu = m;
            }
            if (auto* b = qobject_cast<const QMenuBar*>(object); b != nullptr && bar == nullptr) {
                bar = b;
            }
        }
        if (bar != nullptr && current != action) {
            place.barIndex = static_cast<int>(bar->actions().indexOf(const_cast<QAction*>(current)));
            return place;
        }
        if (menu == nullptr) {
            break;
        }
        place.path.prepend(withoutMnemonic(menu->title()));
        current = menu->menuAction();
    }
    return place;
}

struct Row {
    QString key;
    QString command;
    QString menu;
    QString mudbox;
};

// Commands without a key, under one menu path ("Mesh > UV > Protect").
struct Unbound {
    QString menu;
    QStringList commands;
};

struct Group {
    int barIndex = -1;
    QString title;
    std::vector<Row> keyed;
    std::vector<Unbound> unbound;
};

QString tableRow(const QStringList& cells) {
    return QStringLiteral("| ") + cells.join(QStringLiteral(" | ")) + QStringLiteral(" |\n");
}

void navigationTables(QString& out) {
    out += QStringLiteral("## Navigation\n\n");
    out += QStringLiteral(
        "Preferences > Interface chooses the navigation scheme. Maya is the default and works as "
        "in Mudbox. The tables are each built-in scheme's mouse bindings.\n\n");
    for (const input::NavigationScheme& scheme : input::builtinSchemes()) {
        const bool maya = scheme.id == input::kDefaultSchemeId;
        out += QStringLiteral("### %1%2\n\n")
                   .arg(QString::fromStdString(scheme.name), maya ? QStringLiteral(" (default)") : QString());
        out += maya ? tableRow({QStringLiteral("Mouse"), QStringLiteral("Does"), QStringLiteral("Mudbox")})
                    : tableRow({QStringLiteral("Mouse"), QStringLiteral("Does")});
        out += maya ? QStringLiteral("|---|---|---|\n") : QStringLiteral("|---|---|\n");
        for (const input::NavBinding& binding : scheme.bindings) {
            QStringList cells = {code(describeNavInput(binding)), describeNavAction(binding.action)};
            if (maya) {
                cells << QStringLiteral("Same");
            }
            out += tableRow(cells);
        }
        out += QLatin1Char('\n');
    }
}

void heldKeysTable(QString& out) {
    // Fixed in the stroke code (app/stroke_controller.h), not in the hotkey table.
    out += QStringLiteral("## Held keys while sculpting\n\n");
    out += tableRow({QStringLiteral("Hold"), QStringLiteral("Does"), QStringLiteral("Mudbox")});
    out += QStringLiteral("|---|---|---|\n");
    out += tableRow({code(QStringLiteral("Shift")), QStringLiteral("Smooth with any sculpt brush"),
                     QStringLiteral("Same")});
    out += tableRow({code(QStringLiteral("Ctrl")),
                     QStringLiteral("Invert the brush (dig in instead of raising; unfreeze with Freeze)"),
                     QStringLiteral("Same")});
    out += tableRow({code(QStringLiteral("Ctrl")) + QStringLiteral(" + middle drag"),
                     QStringLiteral("Change the brush size"), QStringLiteral("Same")});
    out += tableRow({code(QStringLiteral("Ctrl")) + QStringLiteral(" + right drag"),
                     QStringLiteral("Change the brush strength"), QStringLiteral("Same")});
    out += tableRow({code(QStringLiteral("Alt")) + QStringLiteral(" during a stroke"),
                     QStringLiteral("End the stroke and navigate"), QStringLiteral("Same")});
    out += QLatin1Char('\n');
}

} // namespace

QStringList menuPathOf(const QAction* action) { return placeOf(action).path; }

QString hotkeySheetMarkdown(const HotkeyManager& hotkeys) {
    const input::HotkeyMap& map = hotkeys.map();
    std::map<std::string, std::string> mudboxKey;
    for (const ParityKey& parity : kParity) {
        mudboxKey[parity.id] = parity.mudbox;
    }

    std::vector<Group> groups;
    const auto groupFor = [&groups](const MenuPlace& place) -> Group& {
        const QString title = place.path.isEmpty() ? QStringLiteral("Not in a menu") : place.path.front();
        for (Group& group : groups) {
            if (group.title == title) {
                return group;
            }
        }
        groups.push_back({place.path.isEmpty() ? 1000 : place.barIndex, title, {}, {}});
        return groups.back();
    };
    for (const QAction* action : hotkeys.actions()) {
        const std::string id = action->objectName().toStdString();
        const std::string shortcut = map.defaultShortcut(id);
        const MenuPlace place = placeOf(action);
        const QString menu = place.path.join(QStringLiteral(" > "));
        Group& group = groupFor(place);
        const QString name = withoutMnemonic(HotkeyManager::displayName(action));
        QString key = shortcut.empty() ? QString() : code(QString::fromStdString(shortcut));
        for (const PlatformKey& platform : kPlatformKeys) {
            if (id == platform.id) {
                key = QString::fromUtf8(platform.text);
            }
        }
        if (key.isEmpty()) {
            const auto same = std::find_if(group.unbound.begin(), group.unbound.end(),
                                           [&menu](const Unbound& u) { return u.menu == menu; });
            if (same == group.unbound.end()) {
                group.unbound.push_back({menu, {name}});
            } else {
                same->commands << name;
            }
            continue;
        }
        QString mudbox = QStringLiteral("Not in Mudbox");
        if (const auto it = mudboxKey.find(id); it != mudboxKey.end()) {
            mudbox = shortcut == input::normalizeShortcut(it->second)
                         ? QStringLiteral("Same")
                         : QStringLiteral("Mudbox: ") + code(QString::fromStdString(it->second));
        }
        group.keyed.push_back({key, name, menu, mudbox});
    }
    std::stable_sort(groups.begin(), groups.end(),
                     [](const Group& a, const Group& b) { return a.barIndex < b.barIndex; });

    QString out;
    out += QStringLiteral("# Hotkeys\n\n");
    out += QStringLiteral(
        "<!-- Generated by `cumadh --write-hotkeys-doc docs/user/hotkeys.md` from Cumadh's default "
        "bindings. Do not edit by hand: the test cumadh_hotkeys_doc_is_current fails when this "
        "page and the app disagree. -->\n\n");
    out += QStringLiteral(
        "Cumadh's default keys. Every key can be changed in Edit > Preferences > Hotkeys, and the "
        "set exported and imported as a file. The **Mudbox** column says whether a key "
        "matches Mudbox's default.\n\n");
    out += QStringLiteral("- `Num+1` is 1 on the numeric keypad; `PgUp` and `PgDown` are Page Up and Page "
                          "Down.\n");
    out += QStringLiteral("- On a Mac, `Ctrl` in these tables is the Command key.\n");
    out += QStringLiteral("- See also: [Getting started](getting-started.md) for navigation, "
                          "[Preferences](preferences.md) to change keys.\n\n");
    navigationTables(out);
    heldKeysTable(out);

    out += QStringLiteral("## Keys by menu\n\n");
    for (const Group& group : groups) {
        if (group.keyed.empty()) {
            continue;
        }
        out += QStringLiteral("### %1\n\n").arg(group.title);
        out += tableRow({QStringLiteral("Key"), QStringLiteral("Command"), QStringLiteral("Menu"),
                         QStringLiteral("Mudbox")});
        out += QStringLiteral("|---|---|---|---|\n");
        for (const Row& row : group.keyed) {
            out += tableRow(
                {row.key, row.command, row.menu.isEmpty() ? QStringLiteral("-") : row.menu, row.mudbox});
        }
        out += QLatin1Char('\n');
    }

    out += QStringLiteral("## Commands without a default key\n\n");
    out += QStringLiteral("These have no key until you give them one in Preferences > Hotkeys.\n\n");
    for (const Group& group : groups) {
        for (const Unbound& unbound : group.unbound) {
            out += QStringLiteral("- **%1:** %2\n")
                       .arg(unbound.menu.isEmpty() ? group.title : unbound.menu,
                            unbound.commands.join(QStringLiteral(", ")));
        }
    }
    out += QLatin1Char('\n');

    out += QStringLiteral("## Tab and the keyboard focus\n\n");
    out += QStringLiteral(
        "- In the viewport, `Tab` brings the next tool tray (Sculpt Tools, Paint Tools) to the front, as in "
        "Mudbox. Paint Mode is `P`.\n"
        "- In panels and dialogs, `Tab` and `Shift+Tab` move the keyboard focus. From the viewport, "
        "`Ctrl+Tab` moves it to the panels and `Shift+Tab` back.\n"
        "- A focused button, slider or list in a panel keeps only the keys that work it (`Space`, `Enter`, "
        "the arrow keys); the single-key hotkeys, `PgUp` and `PgDown` included, still work. A text or "
        "number box keeps what you type.\n");
    return out;
}

bool writeHotkeySheet(const HotkeyManager& hotkeys, const QString& path, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != nullptr) {
            *error = file.errorString();
        }
        return false;
    }
    const QByteArray bytes = hotkeySheetMarkdown(hotkeys).toUtf8();
    if (file.write(bytes) != bytes.size()) {
        if (error != nullptr) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

} // namespace cumadh::app
