#include "io/starter_library.h"

#include "core/json/format_name.h"
#include "core/json/json.h"
#include "io/import.h"

#include <algorithm>
#include <system_error>
#include <unordered_set>

namespace cumadh::io {
namespace {

constexpr std::string_view kFormat = "cumadh-starter-library";
constexpr int kVersion = 1;

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path fromUtf8(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

// A file name with no directory part, not "." or "..".
bool isPlainFileName(std::string_view name) {
    return !name.empty() && name != "." && name != ".." &&
           name.find_first_of("/\\:") == std::string_view::npos;
}

bool isId(std::string_view id) {
    return !id.empty() && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}

// The member `key` as a non-empty string, or an error naming it.
bool readString(const json::Value& value, std::string_view key, bool required, std::string& out,
                std::string& error) {
    const json::Value* member = value.find(key);
    if (member == nullptr && !required) {
        return true;
    }
    if (member == nullptr || !member->isString() || (required && member->asString().empty())) {
        error = "\"" + std::string(key) + "\" must be a" + (required ? " non-empty" : "") + " string";
        return false;
    }
    out = member->asString();
    return true;
}

bool readEntry(const json::Value& value, const std::filesystem::path& folder, StarterEntry& entry,
               std::string& error) {
    if (!value.isObject()) {
        error = "must be an object";
        return false;
    }
    if (!readString(value, "id", true, entry.id, error) ||
        !readString(value, "name", true, entry.name, error) ||
        !readString(value, "description", false, entry.description, error) ||
        !readString(value, "source", true, entry.source, error) ||
        !readString(value, "licence", true, entry.licence, error)) {
        return false;
    }
    if (!isId(entry.id)) {
        error = "\"id\" must be lower-case letters, digits and dashes";
        return false;
    }
    std::string kind;
    if (!readString(value, "kind", true, kind, error)) {
        return false;
    }
    if (kind == "primitive") {
        entry.kind = StarterKind::Primitive;
    } else if (kind == "human") {
        entry.kind = StarterKind::Human;
    } else if (kind == "animal") {
        entry.kind = StarterKind::Animal;
    } else {
        error = "\"kind\" must be \"primitive\", \"human\" or \"animal\"";
        return false;
    }
    std::string file;
    if (!readString(value, "file", true, file, error)) {
        return false;
    }
    if (!isPlainFileName(file) || findImportFormat(fromUtf8(file)) == nullptr) {
        error = "\"file\" must be the name of a mesh file Cumadh imports, in the library's folder";
        return false;
    }
    entry.file = folder / fromUtf8(file);
    return true;
}

} // namespace

std::optional<StarterLibrary> parseStarterIndex(std::string_view text, const std::filesystem::path& folder,
                                                std::string& error) {
    const std::optional<json::Value> document = json::parse(text, error);
    if (!document) {
        return std::nullopt;
    }
    if (!document->isObject()) {
        error = "a starter library index must be a JSON object";
        return std::nullopt;
    }
    const json::Value* format = document->find("format");
    if (format == nullptr || !format->isString() || !json::isFormatName(format->asString(), kFormat)) {
        error = "not a starter library index (\"format\" must be \"cumadh-starter-library\")";
        return std::nullopt;
    }
    const json::Value* version = document->find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() != kVersion) {
        error = "unsupported starter library version (expected 1)";
        return std::nullopt;
    }
    const json::Value* entries = document->find("entries");
    if (entries == nullptr || !entries->isArray()) {
        error = "\"entries\" must be an array";
        return std::nullopt;
    }
    StarterLibrary library;
    std::unordered_set<std::string> ids;
    for (std::size_t i = 0; i < entries->asArray().size(); ++i) {
        StarterEntry entry;
        if (!readEntry(entries->asArray()[i], folder, entry, error)) {
            error = "entry " + std::to_string(i + 1) + ": " + error;
            return std::nullopt;
        }
        if (!ids.insert(entry.id).second) {
            error = "entry " + std::to_string(i + 1) + ": the id \"" + entry.id + "\" is used twice";
            return std::nullopt;
        }
        library.entries.push_back(std::move(entry));
    }
    return library;
}

std::optional<StarterLibrary> loadStarterLibrary(const std::filesystem::path& folder, std::string& error) {
    const std::filesystem::path indexPath = folder / "index.json";
    std::string text;
    if (!json::readSettingsFile(indexPath, text, error)) {
        return std::nullopt;
    }
    std::optional<StarterLibrary> library = parseStarterIndex(text, folder, error);
    if (!library) {
        error = "index.json: " + error;
        return std::nullopt;
    }
    std::error_code ec;
    for (const StarterEntry& entry : library->entries) {
        if (!std::filesystem::is_regular_file(entry.file, ec)) {
            error = "index.json: \"" + entry.id + "\": missing file " + utf8(entry.file.filename());
            return std::nullopt;
        }
    }
    return library;
}

} // namespace cumadh::io
