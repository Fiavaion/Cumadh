#include "sculpt/alpha_library.h"

#include "core/json/format_name.h"
#include "core/json/json.h"
#include "core/scene/scene.h"

#include <algorithm>
#include <cctype>
#include <system_error>
#include <unordered_set>

namespace cumadh::sculpt {
namespace {

constexpr std::string_view kFormat = "cumadh-alpha-library";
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

bool readEntry(const json::Value& value, const std::filesystem::path& folder, AlphaEntry& entry,
               std::string& error) {
    if (!value.isObject()) {
        error = "must be an object";
        return false;
    }
    const json::Value* name = value.find("name");
    if (name == nullptr || !name->isString() || name->asString().empty()) {
        error = "\"name\" must be a non-empty string";
        return false;
    }
    entry.name = name->asString();
    const json::Value* file = value.find("file");
    if (file == nullptr || !file->isString() || !isPlainFileName(file->asString()) ||
        !isAlphaImageFile(fromUtf8(file->asString()))) {
        error = "\"file\" must be the name of a .png, .tif, .tiff or .exr file in the library's folder";
        return false;
    }
    entry.file = folder / fromUtf8(file->asString());
    if (const json::Value* description = value.find("description"); description != nullptr) {
        if (!description->isString()) {
            error = "\"description\" must be a string";
            return false;
        }
        entry.description = description->asString();
    }
    if (const json::Value* tags = value.find("tags"); tags != nullptr) {
        if (!tags->isArray()) {
            error = "\"tags\" must be an array of strings";
            return false;
        }
        for (const json::Value& tag : tags->asArray()) {
            if (!tag.isString()) {
                error = "\"tags\" must be an array of strings";
                return false;
            }
            entry.tags.push_back(tag.asString());
        }
    }
    return true;
}

} // namespace

const AlphaEntry* AlphaLibrary::find(std::string_view name) const {
    const auto match = std::find_if(entries.begin(), entries.end(),
                                    [&](const AlphaEntry& entry) { return entry.name == name; });
    return match != entries.end() ? &*match : nullptr;
}

bool isAlphaImageFile(const std::filesystem::path& file) {
    std::string extension = utf8(file.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".png" || extension == ".tif" || extension == ".tiff" || extension == ".exr";
}

std::optional<AlphaLibrary> parseAlphaLibraryIndex(std::string_view text, const std::filesystem::path& folder,
                                                   std::string& error) {
    const std::optional<json::Value> document = json::parse(text, error);
    if (!document) {
        return std::nullopt;
    }
    if (!document->isObject()) {
        error = "an alpha library index must be a JSON object";
        return std::nullopt;
    }
    const json::Value* format = document->find("format");
    if (format == nullptr || !format->isString() || !json::isFormatName(format->asString(), kFormat)) {
        error = "not an alpha library index (\"format\" must be \"cumadh-alpha-library\")";
        return std::nullopt;
    }
    const json::Value* version = document->find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() != kVersion) {
        error = "unsupported alpha library version (expected 1)";
        return std::nullopt;
    }
    AlphaLibrary library;
    const json::Value* kind = document->find("kind");
    if (kind != nullptr && kind->isString() && kind->asString() == "stamp") {
        library.kind = AlphaKind::Stamp;
    } else if (kind != nullptr && kind->isString() && kind->asString() == "stencil") {
        library.kind = AlphaKind::Stencil;
    } else {
        error = "\"kind\" must be \"stamp\" or \"stencil\"";
        return std::nullopt;
    }
    const json::Value* entries = document->find("entries");
    if (entries == nullptr || !entries->isArray()) {
        error = "\"entries\" must be an array";
        return std::nullopt;
    }
    std::unordered_set<std::string> names;
    for (std::size_t i = 0; i < entries->asArray().size(); ++i) {
        AlphaEntry entry;
        if (!readEntry(entries->asArray()[i], folder, entry, error)) {
            error = "entry " + std::to_string(i + 1) + ": " + error;
            return std::nullopt;
        }
        if (!names.insert(entry.name).second) {
            error = "entry " + std::to_string(i + 1) + ": the name \"" + entry.name + "\" is used twice";
            return std::nullopt;
        }
        library.entries.push_back(std::move(entry));
    }
    return library;
}

std::optional<AlphaLibrary> loadAlphaFolder(const std::filesystem::path& folder, AlphaKind kindWithoutIndex,
                                            std::string& error) {
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        error = "no such folder: " + utf8(folder);
        return std::nullopt;
    }
    const std::filesystem::path indexPath = folder / "index.json";
    if (std::filesystem::exists(indexPath, ec)) {
        std::string text;
        if (!json::readSettingsFile(indexPath, text, error)) {
            return std::nullopt;
        }
        std::optional<AlphaLibrary> library = parseAlphaLibraryIndex(text, folder, error);
        if (!library) {
            error = "index.json: " + error;
            return std::nullopt;
        }
        for (const AlphaEntry& entry : library->entries) {
            if (!std::filesystem::is_regular_file(entry.file, ec)) {
                error = "index.json: \"" + entry.name + "\": missing file " + utf8(entry.file.filename());
                return std::nullopt;
            }
        }
        return library;
    }

    AlphaLibrary library;
    library.kind = kindWithoutIndex;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec) && isAlphaImageFile(it->path())) {
            library.entries.push_back(AlphaEntry{utf8(it->path().stem()), it->path(), {}, {}});
        }
    }
    if (ec) {
        error = "could not list " + utf8(folder) + ": " + ec.message();
        return std::nullopt;
    }
    std::sort(library.entries.begin(), library.entries.end(),
              [](const AlphaEntry& a, const AlphaEntry& b) { return a.file.filename() < b.file.filename(); });
    // Two files can share a stem ("rock.png", "rock.exr"): the second becomes "rock_02"
    // (the Eye_02 rule of scene.h's NameAllocator).
    NameAllocator names;
    for (AlphaEntry& entry : library.entries) {
        entry.name = names.allocate(entry.name);
    }
    return library;
}

} // namespace cumadh::sculpt
