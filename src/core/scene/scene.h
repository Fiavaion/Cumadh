#pragma once

// The scene's objects (ARCHITECTURE §2.4; MUDBOX_PARITY §11 "Object List: multiple
// meshes, visibility").
//
// Each object is a name, a mesh with its subdivision levels (MultiresMesh, M2) and a
// visibility flag. What is drawn, framed and picked is the active level. Materials,
// paint layers, lock and groups arrive with the milestones that need them.

#include "core/mesh/mesh.h"
#include "core/multires/guide_curves.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/uv_controls.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cumadh {

struct SceneObject {
    // A constructor rather than aggregate initialisation, so that `SceneObject{name, mesh,
    // visible}` stays complete as members are added (gcc's -Wmissing-field-initializers).
    SceneObject() = default;
    SceneObject(std::string objectName, MultiresMesh objectMesh, bool isVisible = true)
        : name(std::move(objectName)), mesh(std::move(objectMesh)), visible(isVisible) {}

    std::string name;  // UTF-8, unique within its scene
    MultiresMesh mesh; // built from a plain Mesh as its base level
    bool visible = true;
    // Protect, attract and seam masks for Auto UV over the base's vertices (ADR-025).
    UvControls uvControls{};
    // The remesher's guide curves (Cumadh extension, PRD M5; ADR-026), anchored on the base.
    // Written like the mesh: by its writer under the mesh lock, through undoable commands.
    GuideCurves guides{};
};

struct Scene {
    std::vector<SceneObject> objects;
};

// Hands out object names that are unique among the names it has handed out: `base` if
// it is free, otherwise the first free of "base_02", "base_03", ... "base_99", "base_100",
// ... (suffixes below 100 are zero-padded to two digits; user decision 2026-09-29). An
// empty `base` counts as "mesh". So "Body" three times gives Body, Body_02, Body_03, and
// a later "Body_02" gives "Body_02_02".
//
// Each call costs O(1) on average however many objects share a base: the taken names are
// a hash set, and each base remembers the suffix to try next (names are never given
// back, so every suffix below it stays taken).
class NameAllocator {
  public:
    std::string allocate(std::string_view base);

  private:
    std::unordered_set<std::string> m_taken;
    std::unordered_map<std::string, std::size_t> m_nextSuffix; // per base, from 2
};

// Whether a mesh with these counts can be indexed with 32-bit indices, and if not, which
// count is too large (the vertex count is reported when both are).
enum class IndexFit { Fits, TooManyVertices, TooManyCorners };
IndexFit indexFit(std::size_t vertices, std::size_t corners);

// Appends `source`'s vertices and faces to `target`, renumbering its indices. UVs stay
// per corner: if either mesh has UVs the result has one for every corner, and the
// corners of a mesh without UVs get (0, 0). `target.adjacency` is not updated.
// Returns why and leaves `target` unchanged if the result would have 2^32 or more
// vertices or corners (indices are 32-bit, see indexFit).
IndexFit appendMesh(Mesh& target, const Mesh& source);

// Replaces the objects of `scene` with one visible object called `name` whose mesh is
// all of their base meshes appended in order (appendMesh); subdivision levels are
// dropped (import combines objects before any exist). Each source mesh is freed once it is
// appended, so the peak memory is about the scene plus the largest object. Returns why
// and leaves `scene` unchanged if the result would be too large for 32-bit indices. A
// scene with no objects is left empty.
IndexFit combineObjects(Scene& scene, std::string name);

} // namespace cumadh
