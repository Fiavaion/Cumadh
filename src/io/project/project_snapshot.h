#pragma once

// A copy of what a .cumadh file stores, taken out of a scene so it can be written once the
// scene is free again: autosave (PRD M6 "Autosave + crash recovery"; ADR-028).
//
// snapshotProject copies the base meshes (positions, faces, corners, UVs, masks; not their
// adjacency), each level's detail, sculpt layers and freeze mask, the UV controls, guide
// curves that still match their base, the settings, and each paint layer as its UDIM images.
// Its caller keeps the scene from changing meanwhile (ARCHITECTURE §7: the mesh lock, and no
// stroke or command in flight). It does no encoding or compression, so it is about as fast as
// copying the memory; writeProjectSnapshot then encodes and writes the copy through the same
// entry writer as saveProject. Not copied: the levels' final positions, so the file carries
// no "finalHash" (an optional check the reader skips; ADR-028 says why).

#include "io/project/project.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace cumadh::io {

class ProjectSnapshot {
  public:
    struct Contents; // io-internal (project_snapshot.cpp)

    explicit ProjectSnapshot(std::unique_ptr<Contents> contents);
    ~ProjectSnapshot();
    ProjectSnapshot(const ProjectSnapshot&) = delete;
    ProjectSnapshot& operator=(const ProjectSnapshot&) = delete;

    // The memory the copy holds.
    uint64_t bytes() const;
    const Contents& contents() const { return *m_contents; }

  private:
    std::unique_ptr<Contents> m_contents;
};

// What snapshotProject(project) would hold, from the scene's counts (no copying): for
// checking it fits in memory before copying.
uint64_t estimateSnapshotBytes(const ProjectSave& project);

// Thrown by snapshotProject when a part of the scene cannot be copied for a reason it can
// name (a paint layer's images could not be made); what() says why, in English.
class SnapshotError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// Copies `project` (see above). Throws std::bad_alloc if the memory runs out, SnapshotError
// if a part cannot be copied for another reason it names.
std::unique_ptr<ProjectSnapshot> snapshotProject(const ProjectSave& project);

// Writes the copy to `path` as saveProject would have written the scene, through
// "<path>.tmp" and a rename. Reads only the copy, so it may run on any thread.
ProjectSaveResult writeProjectSnapshot(const std::filesystem::path& path, const ProjectSnapshot& snapshot,
                                       const ProjectControl& control = {});

} // namespace cumadh::io
