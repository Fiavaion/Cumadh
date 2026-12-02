#pragma once

// The .cumadh project file, format version 2 (PRD D11 "Versioned .cumadh project format from
// v1; never break backward reads", M4 "Paint layers survive .cumadh save/load bit-exactly",
// M6; ARCHITECTURE §8; ADR-020, which documents the layout entry by entry).
//
// A zip archive (zip_archive.h) holding:
//   manifest.json                          format, version, objects, camera, bookmarks
//   lights.json                            the light rig (core/material/light_rig.h)
//   objects/<n>/base.bin                   level 0's mesh (MESH, project_blobs.h)
//   objects/<n>/freeze<k>.f32              level k's freeze mask, if it has one (MASK)
//   objects/<n>/uv_<mask>.f32              v2: an Auto UV mask (protect, attract, seams, density), if
//                                          painted (MASK over the base's vertices, ADR-025)
//   objects/<n>/level<k>/detail.f32        level k's base detail (OFFS)
//   objects/<n>/level<k>/layer<id>.f32     sculpt layer `id` of level k (OFFS)
//   objects/<n>/guides.bin                 its guide curves, if it has any (GUID; optional,
//                                          manifest key "guideCurves", ADR-026)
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
// Reading refuses, with a message, anything that is not a well-formed v1 or v2 project (an
// older manifest is first upgraded step by step, project_migrate.h): a
// file that is not a zip or is truncated, a checksum mismatch, malformed JSON, entries
// whose sizes or counts disagree, and a version newer than this reader's ("written by a
// newer Cumadh"). Nothing is changed until the whole file has been read. Nothing is
// allocated from a size the archive alone claims: every blob's size follows from the
// manifest's counts or its own header, every paint image's from its channel, and the open
// as a whole stays within ProjectControl::budget (a hostile file of a few kilobytes cannot
// ask for gigabytes; M4 review B1, F1).

#include "core/material/light_rig.h"
#include "core/material/material.h"
#include "core/multires/memory_estimate.h"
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

namespace cumadh::io {

// 2 (M5, ADR-025): adds each object's optional "uvControls" (Auto UV masks). Version 1
// files are upgraded on reading (project_migrate.h, ADR-028) and open with no controls.
inline constexpr int kProjectFormatVersion = 2;
inline constexpr std::string_view kProjectExtension = ".cumadh";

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
    // The format version the file was written in; older ones were upgraded on reading
    // (project_migrate.h, ADR-028), and Save writes kProjectFormatVersion.
    int formatVersion = 0;
};

struct ProjectControl {
    const std::atomic<bool>* cancel = nullptr;               // set to stop
    std::function<void(double fraction)> progress = nullptr; // on the calling thread
    // Loading only (M4 review B1, F1): what opening may use. cpuBytes bounds the RAM the
    // whole open holds and peaks at (every object's levels, estimated from the manifest's
    // counts before any level is built, with the build's transient peak; the base meshes;
    // the paint layers; each entry while it is read); gpuBytes bounds each object's shown
    // level's GPU buffers. A file that needs more is refused with how much it needs and the
    // limit, before the memory is taken. Zero: no limit.
    MemoryBudget budget;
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

} // namespace cumadh::io
