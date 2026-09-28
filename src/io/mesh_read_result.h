#pragma once

// The result every mesh reader returns (OBJ, PLY, STL, FBX and io::importMesh).

#include "core/mesh/mesh.h"

#include <string>

namespace cre::io {

struct MeshReadResult {
    Mesh mesh;
    std::string error; // empty on success; otherwise a message a user can act on

    bool ok() const { return error.empty(); }
};

} // namespace cre::io
