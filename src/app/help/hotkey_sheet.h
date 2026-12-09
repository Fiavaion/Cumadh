#pragma once

// The hotkey cheat sheet, docs/user/hotkeys.md, generated from the app's real default
// bindings so that it cannot drift from them (PRD M6 "Full hotkey parity table with Mudbox",
// MUDBOX_PARITY §8). `cumadh --write-hotkeys-doc <file>` writes it; the ctest
// cumadh_hotkeys_doc_is_current fails when the committed page differs from what the app would
// write (cmake/CheckHotkeysDoc.cmake), and says how to regenerate it. Writing fails while a
// default key differs from MUDBOX_PARITY §8, so the same test guards parity.
//
// The page lists the mouse and held keys (fixed in the stroke and navigation code, not in
// the hotkey table), then every command with a default key, grouped by menu, then the commands
// without a default key,
// then how Tab shares the viewport with the keyboard focus. It is English, like the rest of
// the guide (docs/user is English-only for now, TD-041).

#include <QString>
#include <QStringList>

class QAction;

namespace cumadh::app {

class HotkeyManager;

// The menus `action` sits in, outermost first and without mnemonics ({"Windows", "Layout"}); empty
// when it is in no menu. The page groups commands by it; Find Command (command_search.h) shows it.
QStringList menuPathOf(const QAction* action);

// The page's Markdown, from the default shortcut of every action `hotkeys` registered.
QString hotkeySheetMarkdown(const HotkeyManager& hotkeys);

// Writes hotkeySheetMarkdown() to `path` (UTF-8, LF line ends). False with `error` if the
// file could not be written.
bool writeHotkeySheet(const HotkeyManager& hotkeys, const QString& path, QString* error);

} // namespace cumadh::app
