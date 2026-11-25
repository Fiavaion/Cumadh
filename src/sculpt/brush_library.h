#pragma once

// The brush preset library (PRD M3 "Brush presets: save/load/export as JSON; default
// library matching Mudbox names").
//
// On disk a library is a folder of cumadh-brush-preset files (brush_preset.h) plus an
// index that gives their order:
//
//   index.json:  { "format": "cumadh-brush-library", "version": 1,
//                  "presets": ["sculpt.json", "smooth.json", ...] }
//   sculpt.json: { "format": "cumadh-brush-preset", "version": 2, "name": "Sculpt", ... }
//
// Preset names are unique within a library. A name that is already taken is changed by
// the Eye_02 rule of the Object List (NameAllocator in core/scene/scene.h): "Wax" becomes
// "Wax_02", then "Wax_03". File names are derived from the names (presetFileStem) and
// kept unique ignoring case, since Windows and macOS file systems ignore it.
//
// Loading is forgiving about single presets and strict about the index: a listed file
// that is missing or does not parse is skipped with a warning (a lab machine must still
// start with the rest of the library), while a missing or malformed index fails.

#include "sculpt/brush_preset.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cumadh::sculpt {

struct BrushLibrary {
    std::vector<BrushPreset> presets;

    // The preset called `name`, or nullptr.
    const BrushPreset* find(std::string_view name) const;
    // Appends `preset`, renamed by the Eye_02 rule if its name is taken, and returns the
    // name it was given.
    std::string add(BrushPreset preset);
};

// The default library: one preset per brush of MUDBOX_PARITY §3's table that Cumadh has an
// operator for (the 17 of PRD M2, in the table's order), each defaultBrushPreset(kind).
BrushLibrary defaultBrushLibrary();

// The file name stem for a preset called `name`: ASCII letters and digits lowercased,
// every other run of characters one '_', no leading or trailing '_' ("Wax, soft" ->
// "wax_soft"); "preset" if nothing is left, and a '_' appended to a name Windows
// reserves ("con" -> "con_").
std::string presetFileStem(std::string_view name);

struct BrushLibraryLoad {
    BrushLibrary library;
    std::vector<std::string> warnings; // one per skipped or renamed preset
};

// Reads the library in `folder` (its index.json and the files it lists).
std::optional<BrushLibraryLoad> loadBrushLibrary(const std::filesystem::path& folder, std::string& error);

// Writes every preset of `library` and then the index into `folder`, creating it if
// needed. Files in the folder that the new index does not list are left alone.
bool saveBrushLibrary(const BrushLibrary& library, const std::filesystem::path& folder, std::string& error);

// The file names saveBrushLibrary gives `library`'s presets, in order.
std::vector<std::string> brushLibraryFileNames(const BrushLibrary& library);

// Replaces the library in `folder`, which holds `previous`, with `next`, so that a failed
// write (a full disk, a profile quota) leaves the old library readable: `next` is written
// whole to a staging folder beside `folder`, its files are then moved in (the index last),
// and only then are the files only `previous` listed removed.
bool replaceBrushLibrary(const BrushLibrary& previous, const BrushLibrary& next,
                         const std::filesystem::path& folder, std::string& error);

// Export: writes one preset to `file`. Import reads one (version 1 or 2).
bool exportBrushPreset(const BrushPreset& preset, const std::filesystem::path& file, std::string& error);
std::optional<BrushPreset> readBrushPresetFile(const std::filesystem::path& file, std::string& error);

// Reads `file` and adds the preset to `library` (renamed if its name is taken); returns
// the name it was given.
std::optional<std::string> importBrushPreset(BrushLibrary& library, const std::filesystem::path& file,
                                             std::string& error);

} // namespace cumadh::sculpt
