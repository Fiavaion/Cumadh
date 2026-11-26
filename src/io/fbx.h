#pragma once

// FBX reading through ufbx (MUDBOX_PARITY §12: import FBX). Binary and ASCII FBX.
//
// Every node that carries a mesh becomes one scene object (MUDBOX_PARITY §11, several
// meshes in the Object List), named after the node and made unique ("Body", "Body_02"),
// in hierarchy order (depth first: a node, then its children in file order, as an
// outliner lists them). Instanced meshes appear once per node that uses them. The
// node's full geometry-to-world transform is baked into the positions, and nodes whose
// transform mirrors (negative determinant) have their face winding reversed so their
// faces keep facing outward. io::importScene can combine the objects into one mesh.
//
// Polygons stay polygons. UVs are kept per corner from the first UV set of each mesh.
// The scene is converted to right-handed Y-up (the Cumadh and Mudbox convention); units
// are left as the file has them. Point and line "faces" (fewer than three corners) are
// dropped, and a node left with no faces gives no object. Normals, materials, skinning,
// blend shapes and animation are ignored.

#include "io/mesh_read_result.h"

#include <filesystem>
#include <string_view>

namespace cumadh::io {

// Parses FBX file contents. The meshes have no adjacency; call rebuildAdjacency() if
// needed. A file with no polygon meshes is an error.
SceneReadResult readFbx(std::string_view data);

// Reads and parses a file. Errors include I/O failures.
SceneReadResult loadFbxFile(const std::filesystem::path& path);

} // namespace cumadh::io
