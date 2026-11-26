#include "sculpt/brush_library.h"

#include "core/json/format_name.h"
#include "core/json/json.h"
#include "core/scene/scene.h"
#include "sculpt/ops/brush_op.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <system_error>

namespace cumadh::sculpt {
namespace {

constexpr std::string_view kFormat = "cumadh-brush-library";
constexpr int kVersion = 1;
constexpr std::string_view kIndexName = "index.json";

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path fromUtf8(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

bool isReservedOnWindows(std::string_view stem) {
    static constexpr std::array<std::string_view, 4> kNames = {"con", "prn", "aux", "nul"};
    if (std::find(kNames.begin(), kNames.end(), stem) != kNames.end()) {
        return true;
    }
    return stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem[3] >= '1' &&
           stem[3] <= '9';
}

bool writeTextFile(const std::filesystem::path& file, const std::string& text, std::string& error) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    if (!stream) {
        error = "could not write " + utf8(file.filename());
        return false;
    }
    stream << text;
    stream.close();
    if (!stream) {
        error = "could not write " + utf8(file.filename());
        return false;
    }
    return true;
}

// A plain "<name>.json" with no directory part.
bool isPresetFileName(std::string_view name) {
    return name.size() > 5 && name.ends_with(".json") &&
           name.find_first_of("/\\:") == std::string_view::npos && name != kIndexName;
}

} // namespace

const BrushPreset* BrushLibrary::find(std::string_view name) const {
    const auto match = std::find_if(presets.begin(), presets.end(),
                                    [&](const BrushPreset& preset) { return preset.name == name; });
    return match != presets.end() ? &*match : nullptr;
}

std::string BrushLibrary::add(BrushPreset preset) {
    NameAllocator names;
    for (const BrushPreset& existing : presets) {
        names.allocate(existing.name);
    }
    preset.name = names.allocate(preset.name.empty() ? std::string_view("Preset") : preset.name);
    presets.push_back(std::move(preset));
    return presets.back().name;
}

BrushLibrary defaultBrushLibrary() {
    BrushLibrary library;
    for (std::size_t i = 0; i < kBrushKindCount; ++i) {
        library.add(defaultBrushPreset(static_cast<BrushKind>(i)));
    }
    return library;
}

std::string presetFileStem(std::string_view name) {
    std::string stem;
    bool gap = false;
    for (const char c : name) {
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!alnum) {
            gap = !stem.empty();
            continue;
        }
        if (gap) {
            stem += '_';
            gap = false;
        }
        stem += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }
    if (stem.empty()) {
        return "preset";
    }
    return isReservedOnWindows(stem) ? stem + "_" : stem;
}

std::optional<BrushLibraryLoad> loadBrushLibrary(const std::filesystem::path& folder, std::string& error) {
    std::string text;
    if (!json::readSettingsFile(folder / kIndexName, text, error)) {
        return std::nullopt;
    }
    const std::optional<json::Value> document = json::parse(text, error);
    if (!document) {
        error = "index.json: " + error;
        return std::nullopt;
    }
    const json::Value* format = document->find("format");
    if (format == nullptr || !format->isString() || !json::isFormatName(format->asString(), kFormat)) {
        error = "index.json: not a brush library (\"format\" must be \"cumadh-brush-library\")";
        return std::nullopt;
    }
    const json::Value* version = document->find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() != kVersion) {
        error = "index.json: unsupported brush library version (expected 1)";
        return std::nullopt;
    }
    const json::Value* files = document->find("presets");
    if (files == nullptr || !files->isArray()) {
        error = "index.json: \"presets\" must be an array of file names";
        return std::nullopt;
    }

    BrushLibraryLoad load;
    for (const json::Value& file : files->asArray()) {
        if (!file.isString() || !isPresetFileName(file.asString())) {
            error = "index.json: \"presets\" must list .json file names in the library's folder";
            return std::nullopt;
        }
        std::string presetError;
        std::optional<BrushPreset> preset =
            readBrushPresetFile(folder / fromUtf8(file.asString()), presetError);
        if (!preset) {
            load.warnings.push_back(file.asString() + ": skipped: " + presetError);
            continue;
        }
        const std::string wanted = preset->name;
        const std::string given = load.library.add(std::move(*preset));
        if (given != wanted) {
            load.warnings.push_back(file.asString() + ": \"" + wanted +
                                    "\" is already in the library; renamed \"" + given + "\"");
        }
    }
    return load;
}

bool saveBrushLibrary(const BrushLibrary& library, const std::filesystem::path& folder, std::string& error) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        error = "could not create the folder " + utf8(folder) + ": " + ec.message();
        return false;
    }
    const std::vector<std::string> fileNames = brushLibraryFileNames(library);
    json::Array index;
    for (std::size_t i = 0; i < library.presets.size(); ++i) {
        if (!exportBrushPreset(library.presets[i], folder / fileNames[i], error)) {
            return false;
        }
        index.emplace_back(fileNames[i]);
    }
    const json::Value document =
        json::Object{{"format", std::string(kFormat)}, {"version", kVersion}, {"presets", std::move(index)}};
    return writeTextFile(folder / kIndexName, json::write(document), error);
}

std::vector<std::string> brushLibraryFileNames(const BrushLibrary& library) {
    NameAllocator stems; // stems are lowercase, so this keeps them unique ignoring case
    std::vector<std::string> names;
    names.reserve(library.presets.size());
    for (const BrushPreset& preset : library.presets) {
        names.push_back(stems.allocate(presetFileStem(preset.name)) + ".json");
    }
    return names;
}

bool replaceBrushLibrary(const BrushLibrary& previous, const BrushLibrary& next,
                         const std::filesystem::path& folder, std::string& error) {
    std::filesystem::path staging = folder;
    staging += ".saving";
    std::error_code ec;
    std::filesystem::remove_all(staging, ec); // left by a save that was cut short
    if (!saveBrushLibrary(next, staging, error)) {
        std::filesystem::remove_all(staging, ec);
        return false;
    }
    std::filesystem::create_directories(folder, ec);
    // The index goes last: until it is replaced, the old one still lists the old library.
    std::vector<std::string> moved = brushLibraryFileNames(next);
    const std::vector<std::string> kept = moved;
    moved.emplace_back(kIndexName);
    for (const std::string& name : moved) {
        std::filesystem::rename(staging / name, folder / name, ec);
        if (ec) {
            error = "could not write " + name + ": " + ec.message();
            std::filesystem::remove_all(staging, ec);
            return false;
        }
    }
    for (const std::string& name : brushLibraryFileNames(previous)) {
        if (std::find(kept.begin(), kept.end(), name) == kept.end()) {
            std::filesystem::remove(folder / name, ec); // a file left behind is not listed, so harmless
        }
    }
    std::filesystem::remove_all(staging, ec);
    return true;
}

bool exportBrushPreset(const BrushPreset& preset, const std::filesystem::path& file, std::string& error) {
    return writeTextFile(file, writeBrushPreset(preset), error);
}

std::optional<BrushPreset> readBrushPresetFile(const std::filesystem::path& file, std::string& error) {
    std::string text;
    if (!json::readSettingsFile(file, text, error)) {
        return std::nullopt;
    }
    return parseBrushPreset(text, error);
}

std::optional<std::string> importBrushPreset(BrushLibrary& library, const std::filesystem::path& file,
                                             std::string& error) {
    std::optional<BrushPreset> preset = readBrushPresetFile(file, error);
    if (!preset) {
        return std::nullopt;
    }
    return library.add(std::move(*preset));
}

} // namespace cumadh::sculpt
