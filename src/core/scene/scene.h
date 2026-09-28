#pragma once

// The scene's objects (ARCHITECTURE §2.4; MUDBOX_PARITY §11 "Object List: multiple
// meshes, visibility").
//
// M1 keeps only what import and the viewport need: each object is a name, a mesh and a
// visibility flag. Multires levels, materials, paint layers, lock and groups arrive with
// the milestones that need them.

#include "core/mesh/mesh.h"

#include <string>
#include <string_view>
#include <vector>

namespace cre {

struct SceneObject {
    std::string name; // UTF-8, unique within its scene
    Mesh mesh;
    bool visible = true;
};

struct Scene {
    std::vector<SceneObject> objects;
};

// `base` if no object in `objects` has that name, otherwise the first free of
// "base_2", "base_3", ... An empty `base` counts as "mesh".
std::string uniqueObjectName(const std::vector<SceneObject>& objects, std::string_view base);

// Appends `source`'s vertices and faces to `target`, renumbering its indices. UVs stay
// per corner: if either mesh has UVs the result has one for every corner, and the
// corners of a mesh without UVs get (0, 0). `target.adjacency` is not updated.
// Returns false and leaves `target` unchanged if the result would have 2^32 or more
// vertices or corners (indices are 32-bit).
bool appendMesh(Mesh& target, const Mesh& source);

// Replaces the objects of `scene` with one visible object called `name` whose mesh is
// all of theirs appended in order (appendMesh). Each source mesh is freed once it is
// appended, so the peak memory is about the scene plus the largest object. Returns
// false and leaves `scene` unchanged if the result would be too large for 32-bit
// indices. A scene with no objects is left empty.
bool combineObjects(Scene& scene, std::string name);

} // namespace cre
