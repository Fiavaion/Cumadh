#pragma once

// What the .cumadh writer writes, as views (project.h, ADR-020; ADR-028). Internal to cumadh_io.
//
// Save views the live scene (viewOf) and writes it while its caller keeps the scene from
// changing; an autosave first copies what the file stores (project_snapshot.h) and views the
// copy, so the copy can be written after the scene is free again. Both go through one entry
// writer (writeProject), so an autosave is the same file a Save would have written, except
// that a copy holds no final positions and so no "finalHash" (ADR-028).

#include "core/image/image.h"
#include "core/json/json.h"
#include "core/material/material.h"
#include "core/mesh/mesh.h"
#include "core/multires/guide_curves.h"
#include "core/multires/sculpt_layers.h"
#include "core/scene/uv_controls.h"
#include "io/project/project.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cumadh::io::project {

// One level above the base: its stored state (ADR-013, ADR-014).
struct LevelSource {
    std::size_t vertices = 0;
    std::span<const Vec3> detail;
    const LayerStack* layers = nullptr;
    std::span<const float> freeze;
    // Hashed into the level's "finalHash"; empty: none (a stale level, or a copy).
    std::span<const Vec3> finals;
};

// A paint channel copied out of its document: its metadata and its layers' images, each
// with the entry it is written to.
struct PaintImageCopy {
    std::string entry;
    Image image;
};
struct PaintChannelCopy {
    std::string entry;
    json::Value metadata;
    std::vector<PaintImageCopy> images;
};

struct ObjectSource {
    const std::string* name = nullptr;
    bool visible = true;
    std::size_t activeLevel = 0;
    const Mesh* base = nullptr; // its positions, faces, corners, UVs and freeze mask
    const UvControls* uvControls = nullptr;
    const GuideCurves* guides = nullptr; // null: none to write
    std::vector<LevelSource> levels;     // level 1 up
    std::optional<Material> material;
    // The paint: a live document (Save), or its copy (an autosave); neither: none.
    const paint::PaintDocument* paint = nullptr;
    std::span<const PaintChannelCopy> paintCopies;
};

struct ProjectSource {
    std::vector<ObjectSource> objects;
    const ProjectSettings* settings = nullptr; // lights, camera, bookmarks
};

// Views of `project`'s live scene, final hashes included.
ProjectSource viewOf(const ProjectSave& project);

// Writes `source` to `path` through "<path>.tmp" and a rename (ADR-020).
ProjectSaveResult writeProject(const std::filesystem::path& path, const ProjectSource& source,
                               const ProjectControl& control);

} // namespace cumadh::io::project
