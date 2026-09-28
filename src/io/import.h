#pragma once

// Mesh import by file extension (MUDBOX_PARITY §12: import OBJ, FBX, PLY, STL).
//
// Each supported format is one row in a table (import.cpp): its extension, a display
// name and a reader function. Adding a format means writing its reader and adding a
// row; the UI builds its file-dialog filter from importFormats().

#include "io/mesh_read_result.h"

#include <filesystem>
#include <span>
#include <string_view>

namespace cre::io {

using MeshReader = MeshReadResult (*)(const std::filesystem::path& path);

struct ImportFormat {
    std::string_view extension; // lower case, with the dot: ".obj"
    std::string_view name;      // the format's own name, e.g. "Wavefront OBJ"
    MeshReader read;
};

// Every format importMesh() accepts, in the order the file dialog lists them.
std::span<const ImportFormat> importFormats();

// The format for `path`'s extension (compared case-insensitively), or nullptr.
const ImportFormat* findImportFormat(const std::filesystem::path& path);

// Reads a mesh with the reader for its extension. An unknown extension is an error, and
// so is running out of memory ("not enough memory to import <path>").
// The mesh comes back without adjacency; call rebuildAdjacency() if it is needed.
MeshReadResult importMesh(const std::filesystem::path& path);

} // namespace cre::io
