#include "core/input/hotkey_map.h"

#include "core/json/json.h"

#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <utility>

namespace cre::input {
namespace {

constexpr std::string_view kFormat = "cre-hotkeys";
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

// One chord, e.g. "shift+ctrl+a" -> "Ctrl+Shift+A". The key is whatever follows the
// last recognised modifier, so "Ctrl++" (Ctrl and the plus key) survives.
std::string normalizeChord(std::string_view chord) {
    chord = trim(chord);
    std::array<bool, kModifierOrder.size()> present{};
    bool consumed = true;
    while (consumed) {
        consumed = false;
        for (std::size_t m = 0; m < kModifierOrder.size(); ++m) {
            const std::string_view name = kModifierOrder[m];
            if (chord.size() > name.size() + 1 && chord[name.size()] == '+' &&
                equalsIgnoringCase(chord.substr(0, name.size()), name)) {
                present[m] = true;
                chord.remove_prefix(name.size() + 1);
                consumed = true;
            }
        }
        if (!consumed && chord.size() > 8 && equalsIgnoringCase(chord.substr(0, 8), "Control+")) {
            present[0] = true; // accept the long spelling too
            chord.remove_prefix(8);
            consumed = true;
        }
    }
    // Letters and named keys start upper case: "a" -> "A", "space" -> "Space".
    std::string key(trim(chord));
    if (!key.empty()) {
        key[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(key[0])));
    }
    std::string out;
    for (std::size_t m = 0; m < kModifierOrder.size(); ++m) {
        if (present[m]) {
            out += kModifierOrder[m];
            out += '+';
        }
    }
    return key.empty() ? std::string() : out + key;
}

// A file name for messages, without the narrow code page (non-Latin names survive).
std::string fileName(const std::filesystem::path& path) {
    const std::u8string name = path.filename().u8string();
    return std::string(name.begin(), name.end());
}

} // namespace

std::string normalizeShortcut(std::string_view shortcut) {
    // Multi-key sequences are chords separated by commas: "Ctrl+K, Ctrl+C". A lone ","
    // key is the key itself.
    std::string out;
    std::size_t start = 0;
    while (start <= shortcut.size()) {
        std::size_t comma = shortcut.find(',', start);
        // A comma that is itself the key ("Ctrl+,") is followed by nothing or by
        // another comma separator; treat a comma right after '+' as the key.
        while (comma != std::string_view::npos && comma > start && shortcut[comma - 1] == '+') {
            comma = shortcut.find(',', comma + 1);
        }
        const std::string_view chord =
            shortcut.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
        const std::string normalized = normalizeChord(chord);
        if (!normalized.empty()) {
            if (!out.empty()) {
                out += ", ";
            }
            out += normalized;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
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
    if (format == nullptr || !format->isString() || format->asString() != kFormat) {
        error = "not a hotkey file (\"format\" must be \"cre-hotkeys\")";
        return false;
    }
    const json::Value* version = document->find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() != kVersion) {
        error = "unsupported hotkey file version (this Cré reads version 1)";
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
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "could not open " + fileName(path);
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return applyJson(text, error, ignoredIds);
}

} // namespace cre::input
