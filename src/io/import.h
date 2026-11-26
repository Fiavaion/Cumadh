#pragma once

// Mesh import by file extension (MUDBOX_PARITY §12: import OBJ, FBX, PLY, STL).
//
// Each supported format is one row in a table (import.cpp): its extension, a display
// name and a reader function. Adding a format means writing its reader and adding a
// row; the UI builds its file-dialog filter from importFormats().
//
// Every import gives a Scene of named objects (core/scene/scene.h). FBX gives one
// object per mesh node (io/fbx.h); OBJ, PLY and STL give one object named after the
// file (OBJ `o` and `g` groups stay in that one mesh).

#include "io/mesh_read_result.h"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace cumadh::io {

using SceneReader = SceneReadResult (*)(const std::filesystem::path& path);

struct ImportFormat {
    std::string_view extension; // lower case, with the dot: ".obj"
    std::string_view name;      // the format's own name, e.g. "Wavefront OBJ"
    SceneReader read;
    bool severalObjects; // the format can hold more than one object (ImportOptions apply)
};

// Every format importScene() accepts, in the order the file dialog lists them.
std::span<const ImportFormat> importFormats();

// The format for `path`'s extension (compared case-insensitively), or nullptr.
const ImportFormat* findImportFormat(const std::filesystem::path& path);

struct ImportOptions {
    // Merge every object into one mesh named after the file (per-corner UVs kept, see
    // cumadh::combineObjects). Off by default: a multi-object file imports as separate
    // objects (user decision 2026-09-28).
    bool combineObjects = false;
};

// Reads a file with the reader for its extension. An unknown extension is an error, and
// so is running out of memory ("not enough memory to import <path>"), and so is a file
// that gives no face at all (empty, only points, or not a mesh: a PNG renamed .obj reads
// as an OBJ with no recognised lines), which would leave nothing to sculpt. The meshes come
// back without adjacency; call rebuildAdjacency() if it is needed.
SceneReadResult importScene(const std::filesystem::path& path, const ImportOptions& options = {});

// The object name used for `path`'s single mesh or combined objects: the file name
// without its extension, as UTF-8 ("mesh" if that is empty).
std::string objectNameForFile(const std::filesystem::path& path);

} // namespace cumadh::io
