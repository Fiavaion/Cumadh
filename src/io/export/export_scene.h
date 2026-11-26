#pragma once

// Exporting the scene with its maps (PRD M4 "Export OBJ/FBX with maps; export layer stack
// flattened or per layer"; MUDBOX_PARITY §12 "Export: OBJ (per level), FBX (with
// materials + map references), ... layer stack flattened/per layer, maps per §6", §9
// "Layer stack per channel; export flattened or per layer").
//
// Writes one OBJ (with its MTL) or FBX holding the visible objects at a chosen level, and
// beside it, in the same folder:
//   - each object's paint, per channel: the composite, flattened as the viewport shows it,
//     as "<file>_<object>_<channel>.<UDIM>.png|exr" (PNG for 8/16-bit channels, EXR for
//     float ones, every bit as painted); with paint layers per layer, also each layer as
//     "<file>_<object>_<channel>_<layer>.<UDIM>.<ext>". The material references the
//     composite.
//   - the textures the object's material names (a file or every tile of a "<UDIM>" set),
//     copied, so the folder is complete on its own (unless copying is turned off, when
//     the material keeps their paths).
// Sculpt layers: flattened, the level is written as it is shown (its visible layers at
// their opacities); per layer, each sculpt layer of that level is also written as its
// own mesh file "<file>_<object>_<layer>.<obj|fbx>" holding the level's base detail plus
// that layer alone at its opacity (what Maya and Blender take as a blend shape target).
// A paint channel overrides the material's texture for the same slot (Diffuse to diffuse,
// and so on; Incandescence is not exported, it has no slot in OBJ or FBX).

#include "core/material/material.h"
#include "core/scene/scene.h"
#include "paint/channel_stack.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cumadh::io {

enum class LayerExport { Flattened, PerLayer };

struct ExportOptions {
    std::filesystem::path path;       // .obj or .fbx
    std::optional<std::size_t> level; // nothing: each object's active level; else that level
                                      // (or the highest an object has, if lower)
    LayerExport sculptLayers = LayerExport::Flattened;
    LayerExport paintLayers = LayerExport::Flattened;
    bool copyTextures = true;
    bool visibleOnly = true;
    // Decimation for export (PRD M5 "Decimation (quadric) for export"; remesh/decimate.h).
    // Nothing: each object's level is written as it is. A ratio in (0, 1): a decimated copy
    // is written instead, triangles, about that share of the level's triangles, its open
    // borders and UV seams kept; the scene is not changed. Per-layer sculpt files use the
    // same decimated triangles (the same vertices, each layer's positions).
    std::optional<float> decimateRatio;
};

struct ExportInput {
    const Scene* scene = nullptr;
    std::vector<std::optional<Material>> materials; // per object; nothing: the default
    std::vector<const paint::PaintDocument*> paint; // per object, or empty
};

struct ExportResult {
    std::string error;                        // empty on success
    std::vector<std::filesystem::path> files; // every file written, the mesh file first
    std::vector<std::string> notes;           // what was left out or changed, and why
    bool ok() const { return error.empty(); }
};

// Exports `input` as `options` says. Reads the scene only; the caller keeps it from
// changing meanwhile. Refuses a level waiting to be re-smoothed (show it first).
ExportResult exportScene(const ExportInput& input, const ExportOptions& options);

// The level's positions with its base detail and only `layer` (kBaseDetail: none) at that
// layer's opacity, visible or not; level 0 and an unknown layer give the level as shown.
std::vector<Vec3> levelPositionsWithLayer(const MultiresMesh& mesh, std::size_t level, uint32_t layer);

// `name` made safe for a file name: letters, digits, '-' and '_' kept, others '_'.
std::string fileNamePart(std::string_view name);

} // namespace cumadh::io
