#pragma once

// Map extraction: the CPU job that bakes texture maps of a high-resolution source surface
// onto a low-resolution target's UV layout (PRD M4 "Map extraction"; MUDBOX_PARITY §6
// "Extract Texture Maps", every map type addable in one job; ARCHITECTURE §7 "Job pool:
// ... baking ... cancellable jobs with progress"; ADR-016, ADR-017).
//
// Pipeline, per UDIM tile (baked_tile.h), per texel row, per texel:
//   1. rasterise: the texel's samples on the target surface (uv_raster.h);
//   2. for each sample, the target point and its frame (target_surface.h), and the
//      corresponding source point (correspondence.h);
//   3. every requested map's value for that sample; a texel is the mean of its samples;
//   then, per map image, displacement scaling and edge padding.
// Maps are core Images in memory (32-bit float, baked_tile.h); writing EXR/TIFF/PNG is
// the io layer's (io/image, ADR-015).
//
// Map values (channels):
//   TangentNormal (3)  the source's normal in the target's MikkTSpace frame, as a
//                      colour in [0, 1] (tangent_space.h; green per GreenChannel).
//   ObjectNormal (3)   the source's normal in object space, as a colour in [0, 1].
//   Displacement (1)   h = dot(S - P, N): the signed distance from the target point P
//                      to its source point S along the target's unit normal N, written
//                      as midpoint + scale * h (defaults 0 and 1: raw object units, the
//                      32-bit "absolute" map renderers read with midlevel 0). Normalise
//                      sets scale = 0.5 / max |h| and midpoint 0.5 so the map spans
//                      [0, 1]; the scale used is in the result.
//   VectorDisplacement (3)  S - P in the chosen space (vector_displacement.h).
//   AmbientOcclusion (1), Cavity (1)  occlusion.h.
// Where the correspondence misses (ray casting found nothing), a sample means "no
// detail": zero displacement, the target's own normal, AO 1, cavity 0.5.
//
// Threads and determinism: rows are shared out on a worker pool (core/math/
// worker_pool.h); each texel is computed from read-only data and written by one thread,
// and AO/cavity directions are seeded per texel sample, so the maps are bit-identical
// for any thread count. Cancellation and progress are checked between batches of rows,
// on the calling thread.

#include "bake/baked_tile.h"
#include "bake/correspondence.h"
#include "bake/tangent_space.h"
#include "bake/vector_displacement.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cumadh {
struct Mesh;
class MultiresMesh;
} // namespace cumadh

namespace cumadh::bake {

enum class MapKind : uint8_t {
    TangentNormal,
    ObjectNormal,
    Displacement,
    VectorDisplacement,
    AmbientOcclusion,
    Cavity
};

uint32_t channelsOf(MapKind kind);

struct MapRequest {
    MapKind kind = MapKind::VectorDisplacement;
    VectorSpace vectorSpace = VectorSpace::AbsoluteTangent; // VectorDisplacement
    GreenChannel green = GreenChannel::OpenGL;              // TangentNormal (§6 "flip Y")
    bool flipRed = false;                                   // normal maps (§6 channel toggles)
    float midpoint = 0.0f;                                  // Displacement
    float scale = 1.0f;                                     // Displacement
    bool normalise = false;                                 // Displacement
    uint32_t rays = 64;                                     // AmbientOcclusion, Cavity
    float distance = 0.0f; // AO max distance / cavity reach; 0: 25 % / 2 % of the source's diagonal
};

struct BakeSettings {
    Method method = Method::Subdivision;
    bool smoothTarget = true;    // Mudbox "Smooth Target Model" (target_surface.h)
    uint32_t smoothSteps = 0;    // subdivision steps of the smoothed target
    bool smoothTargetUVs = true; // Mudbox "Smooth Target UVs"
    float searchDistance = 0.0f; // ray casting; 0: best guess (correspondence.h)
    SampleChoice choice = SampleChoice::Closest;
    uint32_t width = 1024; // per tile (§6 "image size 512-8192")
    uint32_t height = 1024;
    uint32_t supersampling = 1;      // n x n samples per texel (§6 antialiasing 1x/2x/4x)
    uint32_t padding = 2;            // texels (§6 "edge padding")
    std::vector<uint32_t> udims;     // tiles to bake; empty: every tile the UVs use
    Mat3 objectToWorld = kIdentity3; // World vector displacement
    std::vector<MapRequest> maps;
    unsigned threads = 0; // 0: the machine's (core/math/parallel_for.h cap)
    uint64_t seed = 0;    // AO / cavity directions
};

struct BakeInput {
    const Mesh* target = nullptr; // with UVs
    const Mesh* source = nullptr;
};

// Target level `targetLevel` and source level `sourceLevel` (above it) of one multires
// mesh, both current (MultiresMesh::isCurrent): their meshes, and settings.smoothSteps =
// the levels between them, so the Subdivision method applies.
bool levelsInput(const MultiresMesh& mesh, std::size_t targetLevel, std::size_t sourceLevel, BakeInput& input,
                 BakeSettings& settings, std::string& error);

struct BakedMap {
    MapRequest request;
    std::vector<BakedTile> tiles; // one per baked tile, ascending UDIM
    float midpoint = 0.0f;        // Displacement: as written (after Normalise)
    float scale = 1.0f;
};

struct BakeResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    Method method = Method::Subdivision; // the method used
    std::string note;                    // why the method differs from the one asked for
    float searchDistance = 0.0f;         // ray casting: the distance used
    uint64_t samples = 0;                // texel samples evaluated
    uint64_t misses = 0;                 // of which found no source point
    std::vector<BakedMap> maps;          // in request order
};

struct BakeControl {
    const std::atomic<bool>* cancel = nullptr;               // set to stop; the result says cancelled
    std::function<void(double fraction)> progress = nullptr; // on the calling thread
};

BakeResult bakeMaps(const BakeInput& input, const BakeSettings& settings, const BakeControl& control = {});

} // namespace cumadh::bake
