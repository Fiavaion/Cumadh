#pragma once

// How much memory a subdivision level takes, computed from its element counts before
// the level exists (PRD M2 "max level guard with memory estimate", MUDBOX_PARITY §7
// "memory warning above estimate").
//
// Every term is a sizeof times a count, so the estimate can be checked against the
// vectors' real capacities (MultiresMesh::allocatedBytes) and against the process's
// memory (cumadh_multires_bench). Catmull-Clark refinement predicts the next level's
// counts exactly: a level with V vertices, E edges, F faces and C face corners
// becomes one with V + E + F vertices, 2E + C edges, C faces (every n-gon becomes n
// quads) and 4C corners.

#include <cstdint>

namespace cumadh {

struct LevelCounts {
    uint64_t vertices = 0;
    uint64_t edges = 0;
    uint64_t faces = 0;
    uint64_t corners = 0;
    bool uvs = false; // one UV per corner

    friend bool operator==(const LevelCounts&, const LevelCounts&) = default;
};

// The counts of the level one Catmull-Clark step above `level`.
LevelCounts refinedCounts(const LevelCounts& level);

struct MemoryEstimate {
    // RAM the level keeps: its mesh (final positions, faces, corners, UVs) and, above
    // the base, its smoothed positions, tangent frames and detail offsets.
    uint64_t cpuBytes = 0;
    // RAM the level's BVH (core/bvh/level_bvh.h) takes while the level is shown: three
    // indices per vertex (owner, slot, slot's vertex) and a few hundred bytes per leaf.
    // Only the shown level has one, so adding a level also frees the previous one's.
    uint64_t bvhBytes = 0;
    // GPU buffers that display it (render::GpuMesh: positions, normals, the freeze mask,
    // triangle and wireframe edge indices). Only the active level is on the GPU.
    uint64_t gpuBytes = 0;
    // Extra RAM needed only while the level is built from the one below (the
    // OpenSubdiv refiner, UV welding) and while it is prepared for upload (the largest
    // of the normal, triangle and edge arrays the upload computes). Freed afterwards.
    uint64_t transientBytes = 0;
};

// What adding one level above a level with counts `top` costs.
MemoryEstimate estimateNextLevel(const LevelCounts& top);

// Bytes of RAM a level's own arrays take (MemoryEstimate::cpuBytes). `base` is true
// for level 0, which has no smoothed positions, frames or offsets of its own.
uint64_t levelCpuBytes(const LevelCounts& counts, bool base);
// Bytes of GPU memory to display a level (MemoryEstimate::gpuBytes).
uint64_t levelGpuBytes(const LevelCounts& counts);
// Bytes of RAM a level's BVH takes (MemoryEstimate::bvhBytes).
uint64_t levelBvhBytes(const LevelCounts& counts);
// Extra RAM while building the level above `parent` and preparing it for upload.
uint64_t buildTransientBytes(const LevelCounts& parent);

// Limits on adding levels. Zero means no limit.
struct MemoryBudget {
    uint64_t cpuBytes = 0; // RAM for all levels together, plus the transient peak
    uint64_t gpuBytes = 0; // GPU memory for the displayed level
};

} // namespace cumadh
