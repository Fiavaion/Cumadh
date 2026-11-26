#pragma once

// The hotkey map (MUDBOX_PARITY §8, PRD M1 "hotkeys remappable and persisted"): every
// command is a named action ("view.frameAll") with a default shortcut, and the user
// can rebind, clear, reset, import and export them.
//
// Shortcuts are text in Qt's portable format ("Ctrl+1", "Num+7", "Space"), so this
// layer stays Qt-free while the app converts with QKeySequence::fromString /
// toString(PortableText). Text is normalised (normalizeShortcut) before it is stored or
// compared, so "shift+ctrl+a" and "Ctrl+Shift+A" are the same shortcut.
//
// File format (import, export and the persisted preferences):
//
//   { "format": "cumadh-hotkeys", "version": 1,
//     "hotkeys": { "view.frameAll": "A", "view.wireframe": "W", "file.import": "" } }
//
// An empty string means "no shortcut". Actions missing from a file keep their current
// shortcut (so a file from an older Cumadh leaves new commands on their defaults), and
// actions the file names but this Cumadh does not know are ignored and reported.

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace cumadh::input {

// Canonical form of a shortcut: modifiers in the order Ctrl, Alt, Shift, Meta, Num;
// keys in Qt's portable spelling ("pgup" -> "PgUp", "escape" -> "Esc", "a" -> "A");
// chords of a multi-key sequence joined by ", ". The comma key is bindable: ",",
// "Ctrl+," and "Ctrl+K, ," keep it.
std::string normalizeShortcut(std::string_view shortcut);

struct HotkeyConflict {
    std::string shortcut;
    std::vector<std::string> actionIds; // two or more, in registration order
};

class HotkeyMap {
  public:
    // Registers a command. Registering an existing id replaces its default and resets
    // its shortcut to it.
    void addAction(std::string_view id, std::string_view defaultShortcut);

    bool contains(std::string_view id) const { return find(id) != nullptr; }
    // Registration order.
    std::vector<std::string> actionIds() const;

    // Current and default shortcuts ("" for none, or for an unknown id).
    std::string shortcut(std::string_view id) const;
    std::string defaultShortcut(std::string_view id) const;

    // Rebinds `id` (normalised; "" clears it). Returns false for an unknown id. Does
    // not refuse conflicts: callers check actionsUsing() first to warn the user.
    bool setShortcut(std::string_view id, std::string_view shortcut);
    void resetToDefault(std::string_view id);
    void resetAllToDefaults();

    // Actions other than `exceptId` bound to `shortcut` (empty shortcuts never clash).
    std::vector<std::string> actionsUsing(std::string_view shortcut, std::string_view exceptId = {}) const;
    // Every shortcut bound to more than one action.
    std::vector<HotkeyConflict> conflicts() const;
    // Resolves every conflict by keeping the shortcut on the first action (registration
    // order) and clearing it from the others. Returns the conflicts it resolved, so the
    // caller can report them. Used when loading saved hotkeys, where nobody is there to ask.
    std::vector<HotkeyConflict> clearConflicts();

    // Serialisation in the file format above. toJson() lists every action.
    std::string toJson() const;
    // Applies a document. On a format error returns false, sets `error` and leaves the
    // map unchanged. `ignoredIds` (optional) receives ids this map does not know.
    bool applyJson(std::string_view text, std::string& error, std::vector<std::string>* ignoredIds = nullptr);

    // File helpers around toJson / applyJson. A missing file is an error for load();
    // callers treat "no file yet" as "all defaults" themselves. load() refuses files
    // over json::kMaxSettingsFileBytes.
    bool save(const std::filesystem::path& path, std::string& error) const;
    bool load(const std::filesystem::path& path, std::string& error,
              std::vector<std::string>* ignoredIds = nullptr);

  private:
    struct Entry {
        std::string id;
        std::string defaultShortcut;
        std::string shortcut;
    };
    const Entry* find(std::string_view id) const;
    Entry* find(std::string_view id);

    std::vector<Entry> m_entries;
};

} // namespace cumadh::input
