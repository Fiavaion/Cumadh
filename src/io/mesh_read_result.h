#pragma once

// What the readers return. The single-mesh formats (OBJ, PLY, STL) read one Mesh;
// FBX and io::importScene read a Scene of named objects (core/scene/scene.h).

#include "core/mesh/mesh.h"
#include "core/scene/scene.h"

#include <string>

namespace cumadh::io {

struct MeshReadResult {
    Mesh mesh;
    std::string error; // empty on success; otherwise a message a user can act on

    bool ok() const { return error.empty(); }
};

struct SceneReadResult {
    Scene scene;       // on success, at least one object, each with at least one face
    std::string error; // empty on success; otherwise a message a user can act on

    bool ok() const { return error.empty(); }
};

} // namespace cumadh::io
