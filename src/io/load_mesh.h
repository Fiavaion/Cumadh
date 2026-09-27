#pragma once

// One entry point for mesh import (MUDBOX_PARITY §12: import OBJ, FBX, PLY, STL).
// The reader is chosen by file extension, compared case-insensitively.

#include "io/mesh_read_result.h"

#include <filesystem>
#include <span>
#include <string_view>

namespace cre::io {

// The extensions loadMesh accepts, lower case with the dot: ".obj", ".ply", ".stl", ".fbx".
std::span<const std::string_view> supportedMeshExtensions();

// Loads a mesh file with the reader for its extension. An unknown extension is an
// error, as is anything the reader reports. The returned mesh has no adjacency; call
// rebuildAdjacency() if needed.
MeshReadResult loadMesh(const std::filesystem::path& path);

} // namespace cre::io
