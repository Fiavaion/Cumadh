#include "core/input/hotkey_map.h"

#include "core/json/format_name.h"
#include "core/json/json.h"

#include <array>
#include <cctype>
#include <fstream>
#include <utility>

namespace cumadh::input {
namespace {

constexpr std::string_view kFormat = "cumadh-hotkeys";
constexpr int kVersion = 1;

// Qt's portable modifier names, in the order QKeySequence writes them.
constexpr std::array<std::string_view, 5> kModifierOrder = {"Ctrl", "Alt", "Shift", "Meta", "Num"};

bool equalsIgnoringCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

// Qt's portable key names (QKeySequence::toString(PortableText)) and common
// alternative spellings, lower case, mapped to the portable name. Qt reads key names
// case-insensitively, so "pgup" and "PgUp" are the same key: normalising them to one
// spelling makes equal shortcuts compare equal (conflict detection).
struct KeyName {
    std::string_view spelling;
    std::string_view portable;
};
constexpr KeyName kKeyNames[] = {
    {"space", "Space"},     {"esc", "Esc"},
    {"escape", "Esc"},      {"tab", "Tab"},
    {"backtab", "Backtab"}, {"backspace", "Backspace"},
    {"return", "Return"},   {"enter", "Enter"},
    {"ins", "Ins"},         {"insert", "Ins"},
    {"del", "Del"},         {"delete", "Del"},
    {"pause", "Pause"},     {"print", "Print"},
    {"sysreq", "SysReq"},   {"home", "Home"},
    {"end", "End"},         {"left", "Left"},
    {"up", "Up"},           {"right", "Right"},
    {"down", "Down"},       {"pgup", "PgUp"},
    {"pageup", "PgUp"},     {"pgdown", "PgDown"},
    {"pagedown", "PgDown"}, {"capslock", "CapsLock"},
    {"numlock", "NumLock"}, {"scrolllock", "ScrollLock"},
    {"menu", "Menu"},       {"help", "Help"},
};

// The canonical spelling of one key: its portable name if it has one, otherwise the
// first letter upper case and the rest lower case ("a" -> "A", "f5" -> "F5").
std::string canonicalKey(std::string_view key) {
    std::string lower(key);
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    for (const KeyName& name : kKeyNames) {
        if (name.spelling == lower) {
            return std::string(name.portable);
        }
    }
    if (!lower.empty()) {
        lower[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(lower[0])));
    }
    return lower;
}

// Removes one chord from the front of `rest`, with the ',' that separates it from the
// next, and returns it normalised: "shift+ctrl+a" -> "Ctrl+Shift+A". Modifiers are
// recognised only when followed by '+' and something more, so the key may itself be
// '+' ("Ctrl++") or ',' ("Ctrl+,", or a lone ","): a ',' where a key is expected is
// the comma key, not a separator.
std::string takeChord(std::string_view& rest) {
    rest = trim(rest);
    std::array<bool, kModifierOrder.size()> present{};
    bool consumed = true;
    while (consumed) {
        consumed = false;
        for (std::size_t m = 0; m < kModifierOrder.size(); ++m) {
            const std::string_view name = kModifierOrder[m];
            if (rest.size() > name.size() + 1 && rest[name.size()] == '+' &&
                equalsIgnoringCase(rest.substr(0, name.size()), name)) {
                present[m] = true;
                rest.remove_prefix(name.size() + 1);
                consumed = true;
            }
        }
        if (!consumed && rest.size() > 8 && equalsIgnoringCase(rest.substr(0, 8), "Control+")) {
            present[0] = true; // accept the long spelling too
            rest.remove_prefix(8);
            consumed = true;
        }
    }
    std::string_view key;
    if (!rest.empty() && rest.front() == ',') {
        key = rest.substr(0, 1);
        rest.remove_prefix(1);
    } else {
        const std::size_t comma = rest.find(',');
        key = trim(rest.substr(0, comma));
        rest.remove_prefix(comma == std::string_view::npos ? rest.size() : comma);
    }
    rest = trim(rest);
    if (!rest.empty() && rest.front() == ',') {
        rest.remove_prefix(1); // the separator before the next chord
    }
    if (key.empty()) {
        return {};
    }
    std::string out;
    for (std::size_t m = 0; m < kModifierOrder.size(); ++m) {
        if (present[m]) {
            out += kModifierOrder[m];
            out += '+';
        }
    }
    return out + canonicalKey(key);
}

// A file name for messages, without the narrow code page (non-Latin names survive).
std::string fileName(const std::filesystem::path& path) {
    const std::u8string name = path.filename().u8string();
    return std::string(name.begin(), name.end());
}

} // namespace

std::string normalizeShortcut(std::string_view shortcut) {
    // Multi-key sequences are chords separated by commas: "Ctrl+K, Ctrl+C".
    std::string out;
    std::string_view rest = shortcut;
    while (!trim(rest).empty()) {
        const std::string chord = takeChord(rest);
        if (chord.empty()) {
            continue;
        }
        if (!out.empty()) {
            out += ", ";
        }
        out += chord;
    }
    return out;
}

const HotkeyMap::Entry* HotkeyMap::find(std::string_view id) const {
    for (const Entry& entry : m_entries) {
        if (entry.id == id) {
            return &entry;
        }
    }
    return nullptr;
}

HotkeyMap::Entry* HotkeyMap::find(std::string_view id) {
    return const_cast<Entry*>(std::as_const(*this).find(id));
}

void HotkeyMap::addAction(std::string_view id, std::string_view defaultShortcut) {
    const std::string normalized = normalizeShortcut(defaultShortcut);
    if (Entry* existing = find(id)) {
        existing->defaultShortcut = normalized;
        existing->shortcut = normalized;
        return;
    }
    m_entries.push_back({std::string(id), normalized, normalized});
}

std::vector<std::string> HotkeyMap::actionIds() const {
    std::vector<std::string> ids;
    ids.reserve(m_entries.size());
    for (const Entry& entry : m_entries) {
        ids.push_back(entry.id);
    }
    return ids;
}

std::string HotkeyMap::shortcut(std::string_view id) const {
    const Entry* entry = find(id);
    return entry != nullptr ? entry->shortcut : std::string();
}

std::string HotkeyMap::defaultShortcut(std::string_view id) const {
    const Entry* entry = find(id);
    return entry != nullptr ? entry->defaultShortcut : std::string();
}

bool HotkeyMap::setShortcut(std::string_view id, std::string_view shortcut) {
    Entry* entry = find(id);
    if (entry == nullptr) {
        return false;
    }
    entry->shortcut = normalizeShortcut(shortcut);
    return true;
}

void HotkeyMap::resetToDefault(std::string_view id) {
    if (Entry* entry = find(id)) {
        entry->shortcut = entry->defaultShortcut;
    }
}

void HotkeyMap::resetAllToDefaults() {
    for (Entry& entry : m_entries) {
        entry.shortcut = entry.defaultShortcut;
    }
}

std::vector<std::string> HotkeyMap::actionsUsing(std::string_view shortcut, std::string_view exceptId) const {
    std::vector<std::string> ids;
    const std::string normalized = normalizeShortcut(shortcut);
    if (normalized.empty()) {
        return ids;
    }
    for (const Entry& entry : m_entries) {
        if (entry.id != exceptId && entry.shortcut == normalized) {
            ids.push_back(entry.id);
        }
    }
    return ids;
}

std::vector<HotkeyConflict> HotkeyMap::clearConflicts() {
    std::vector<HotkeyConflict> found = conflicts();
    for (const HotkeyConflict& conflict : found) {
        for (std::size_t i = 1; i < conflict.actionIds.size(); ++i) {
            setShortcut(conflict.actionIds[i], "");
        }
    }
    return found;
}

std::vector<HotkeyConflict> HotkeyMap::conflicts() const {
    std::vector<HotkeyConflict> result;
    for (std::size_t i = 0; i < m_entries.size(); ++i) {
        const std::string& shortcut = m_entries[i].shortcut;
        if (shortcut.empty()) {
            continue;
        }
        bool reported = false; // an earlier entry already started this group
        for (std::size_t j = 0; j < i && !reported; ++j) {
            reported = m_entries[j].shortcut == shortcut;
        }
        if (reported) {
            continue;
        }
        HotkeyConflict conflict{shortcut, {m_entries[i].id}};
        for (std::size_t j = i + 1; j < m_entries.size(); ++j) {
            if (m_entries[j].shortcut == shortcut) {
                conflict.actionIds.push_back(m_entries[j].id);
            }
        }
        if (conflict.actionIds.size() > 1) {
            result.push_back(std::move(conflict));
        }
    }
    return result;
}

std::string HotkeyMap::toJson() const {
    json::Object hotkeys;
    for (const Entry& entry : m_entries) {
        hotkeys.emplace_back(entry.id, entry.shortcut);
    }
    const json::Object document{
        {"format", std::string(kFormat)},
        {"version", kVersion},
        {"hotkeys", std::move(hotkeys)},
    };
    return json::write(document);
}

bool HotkeyMap::applyJson(std::string_view text, std::string& error, std::vector<std::string>* ignoredIds) {
    std::optional<json::Value> document = json::parse(text, error);
    if (!document) {
        return false;
    }
    const json::Value* format = document->find("format");
    if (format == nullptr || !format->isString() || !json::isFormatName(format->asString(), kFormat)) {
        error = "not a hotkey file (\"format\" must be \"cumadh-hotkeys\")";
        return false;
    }
    const json::Value* version = document->find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() != kVersion) {
        error = "unsupported hotkey file version (this Cumadh reads version 1)";
        return false;
    }
    const json::Value* hotkeys = document->find("hotkeys");
    if (hotkeys == nullptr || !hotkeys->isObject()) {
        error = "a hotkey file needs a \"hotkeys\" object";
        return false;
    }
    for (const json::Member& member : hotkeys->asObject()) {
        if (!member.second.isString()) {
            error = "the shortcut for \"" + member.first + "\" must be a string";
            return false;
        }
    }
    // Validated: now apply.
    for (const json::Member& member : hotkeys->asObject()) {
        if (!setShortcut(member.first, member.second.asString()) && ignoredIds != nullptr) {
            ignoredIds->push_back(member.first);
        }
    }
    return true;
}

bool HotkeyMap::save(const std::filesystem::path& path, std::string& error) const {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const std::string text = toJson();
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    file.close();
    if (!file) {
        error = "could not write " + fileName(path);
        return false;
    }
    return true;
}

bool HotkeyMap::load(const std::filesystem::path& path, std::string& error,
                     std::vector<std::string>* ignoredIds) {
    std::string text;
    if (!json::readSettingsFile(path, text, error)) {
        return false;
    }
    return applyJson(text, error, ignoredIds);
}

} // namespace cumadh::input
