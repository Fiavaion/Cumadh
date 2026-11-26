#pragma once

// What the mesh exporters write (MUDBOX_PARITY §12 "Export: OBJ (per level), FBX (with
// materials + map references)"; PRD M4 "Export OBJ/FBX with maps"): meshes at a chosen
// level with their UVs, and materials whose channels are colours or texture files.
// Built by export_scene.h from the scene, or by a test directly; written by obj_export.h
// and fbx_export.h.

#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cumadh::io {

// The texture slots both formats can name. Mudbox's channels (MUDBOX_PARITY §9) plus the
// extracted displacement map (§6).
enum class MapSlot { Diffuse, Specular, Gloss, Bump, Normal, Reflection, Emissive, Opacity, Displacement };

struct ExportMaterial {
    std::string name;
    Vec3 diffuse{0.8f, 0.8f, 0.8f}; // linear
    Vec3 specular{0.04f, 0.04f, 0.04f};
    float gloss = 0.5f; // 0-1
    // Absolute paths of image files, or of "<UDIM>" tile sets; written relative to the
    // exported file where they lie beside or below it.
    std::vector<std::pair<MapSlot, std::filesystem::path>> maps;
};

struct ExportMesh {
    std::string name;
    const Mesh* topology = nullptr;      // faces, corners and UVs
    std::span<const Vec3> positions;     // one per vertex of `topology`
    std::optional<std::size_t> material; // index into ExportScene::materials
};

struct ExportScene {
    std::vector<ExportMesh> meshes;
    std::vector<ExportMaterial> materials;
};

// `map` as an exported file names it: relative to `folder` when it lies inside it,
// otherwise absolute; always with forward slashes.
std::string mapReference(const std::filesystem::path& map, const std::filesystem::path& folder);

} // namespace cumadh::io
