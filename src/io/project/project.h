#pragma once

// The .cre project file, format version 1 (PRD D11 "Versioned .cre project format from
// v1; never break backward reads", M4 "Paint layers survive .cre save/load bit-exactly",
// M6; ARCHITECTURE §8; ADR-020, which documents the layout entry by entry).
//
// A zip archive (zip_archive.h) holding:
//   manifest.json                          format, version, objects, camera, bookmarks
//   lights.json                            the light rig (core/material/light_rig.h)
//   objects/<n>/base.bin                   level 0's mesh (MESH, project_blobs.h)
//   objects/<n>/freeze<k>.f32              level k's freeze mask, if it has one (MASK)
//   objects/<n>/level<k>/detail.f32        level k's base detail (OFFS)
//   objects/<n>/level<k>/layer<id>.f32     sculpt layer `id` of level k (OFFS)
//   objects/<n>/material.json              the object's material (core/material)
//   objects/<n>/paint/<channel>.json       a paint channel's stack (paint_persistence.h)
//   objects/<n>/paint/<channel>/layer<id>.<udim>.png|exr   its layers' images
// JSON entries are deflated; binary entries and images are stored (ARCHITECTURE §8).
//
// Levels above the base are not stored as meshes: a level is one Catmull-Clark step of
// the level below (ADR-008), so loading rebuilds each level from the one below exactly as
// adding it did and puts back its detail, layers and mask; the final positions are then
// the same bits (ADR-009, ADR-013: a level is a pure function of the level below and its
// offsets). The manifest keeps a hash of each current level's final positions, and a
// load that rebuilds different bits says so in its warnings (a later subdivision change
// would; v1 files keep meaning ADR-008's rules). A level that was stale when saved
// (waiting to be re-smoothed after an edit below) loads current: what showing it gives.
//
// Writes go to "<path>.tmp", which is renamed over `path` only once complete.
// Reading refuses, with a message, anything that is not a well-formed v1 project: a
// file that is not a zip or is truncated, a checksum mismatch, malformed JSON, entries
// whose sizes or counts disagree, and a version newer than this reader's ("written by a
// newer Cré"). Nothing is changed until the whole file has been read.

#include "core/material/light_rig.h"
#include "core/material/material.h"
#include "core/scene/camera.h"
#include "core/scene/camera_bookmarks.h"
#include "core/scene/scene.h"
#include "paint/channel_stack.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cre::io {

inline constexpr int kProjectFormatVersion = 1;
inline constexpr std::string_view kProjectExtension = ".cre";

// What travels with the scene's objects.
struct ProjectSettings {
    std::vector<std::optional<Material>> materials; // per object; nothing: the default
    std::optional<LightRig> lights;
    std::optional<Camera> camera;
    CameraBookmarks bookmarks;
};

struct ProjectSave {
    const Scene* scene = nullptr;
    ProjectSettings settings;
    std::vector<const paint::PaintDocument*> paint; // per object, or empty; null: no paint
};

struct ProjectLoad {
    // Moved, never copied (LESSON-BUILD-018: the paint documents cannot be).
    ProjectLoad() = default;
    ProjectLoad(ProjectLoad&&) = default;
    ProjectLoad& operator=(ProjectLoad&&) = default;
    ProjectLoad(const ProjectLoad&) = delete;
    ProjectLoad& operator=(const ProjectLoad&) = delete;

    Scene scene;
    ProjectSettings settings;
    std::vector<std::unique_ptr<paint::PaintDocument>> paint; // per object; null: no paint
    std::vector<std::string> warnings;                        // read, but not quite as written
};

struct ProjectControl {
    const std::atomic<bool>* cancel = nullptr;               // set to stop
    std::function<void(double fraction)> progress = nullptr; // on the calling thread
};

struct ProjectSaveResult {
    std::string error; // empty on success
    bool cancelled = false;
    bool ok() const { return error.empty() && !cancelled; }
};

struct ProjectReadResult {
    std::optional<ProjectLoad> project;
    std::string error;
    bool cancelled = false;
    bool ok() const { return project.has_value(); }
};

// Saves `project` to `path`. Reads the scene only; the caller keeps it from changing
// meanwhile (ARCHITECTURE §7).
ProjectSaveResult saveProject(const std::filesystem::path& path, const ProjectSave& project,
                              const ProjectControl& control = {});
ProjectReadResult loadProject(const std::filesystem::path& path, const ProjectControl& control = {});

} // namespace cre::io
