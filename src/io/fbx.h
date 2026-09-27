#pragma once

// FBX reading through ufbx (MUDBOX_PARITY §12: import FBX). Binary and ASCII FBX.
//
// Every node that carries a mesh contributes one copy of it (so instanced meshes appear
// once per instance), with the node's full geometry-to-world transform baked into the
// positions, and all of them are merged into one Mesh. One mesh is what the rest of
// M1 works with; returning separate objects waits until the scene has more than one
// sculptable mesh. Nodes whose transform mirrors (negative determinant) have their
// face winding reversed so their faces keep facing outward.
//
// Polygons stay polygons. UVs are kept per corner from the first UV set of each mesh;
// meshes without UVs get (0, 0) corners if any other mesh has them. The scene is
// converted to right-handed Y-up (the Cré and Mudbox convention); units are left as
// the file has them. Point and line "faces" (fewer than three corners) are dropped.
// Normals, materials, skinning, blend shapes and animation are ignored.

#include "io/mesh_read_result.h"

#include <filesystem>
#include <string_view>

namespace cre::io {

// Parses FBX file contents. The returned mesh has no adjacency; call rebuildAdjacency()
// if needed. A file with no polygon meshes is an error.
MeshReadResult readFbx(std::string_view data);

// Reads and parses a file. Errors include I/O failures.
MeshReadResult loadFbxFile(const std::filesystem::path& path);

} // namespace cre::io
