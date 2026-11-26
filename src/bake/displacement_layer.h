#pragma once

// Displacement Map -> Sculpt Layer: a displacement or vector displacement map applied to a
// subdivision level as a new sculpt layer (MUDBOX_PARITY §6 "Vector displacement
// round-trip: ... import applies a scalar/vector map back to a level as a new layer";
// ADR-031). The inverse of map extraction (bake_maps.h) with the same conventions, so a
// map Cumadh extracted from level L against level B re-imports onto level L of the same base
// as the detail it was extracted from.
//
// The surface the map is applied against is the one it was extracted against (ADR-016,
// "Smooth Target Model" on): level B's final positions subdivided L - B times by Cumadh's own
// Catmull-Clark, UVs smoothed or linear as at extraction (target_surface.h). It has level
// L's topology vertex for vertex, so each vertex of level L reads the map at its own UVs:
//
//   per corner of the vertex, the map's value at the corner's UV, bilinear between texel
//   centres and clamped at the tile's border (baked_tile.h's layout), from the UDIM tile
//   of the corner's face (the tile its UV centroid lies in, as extraction chose tiles);
//   v = (value - midpoint) * scale, per channel;
//   Scalar: d = v.x * N, with N the surface's unit vertex normal (the angle-weighted
//           normal extraction measured h along: h = dot(S - P, N));
//   Vector: d = decodeVectorDisplacement(space, v, ...) (vector_displacement.h) in the
//           frame of that corner (its MikkTSpace tangent and sign, the vertex normal, the
//           derivatives of its first triangle for relative tangent space);
//   then d averaged over the vertex's distinct (UV, tile) corners: a vertex on a UV seam
//   (or a tile border) has two or more, and each side's map says what the vertex should
//   do; inside an island all of its corners share one UV and that one value is taken as
//   is (no averaging rounding).
//
// The layer adds d to whatever the level shows: offset = frames[v].toLocal(d) in the
// level's own tangent frame (ADR-008), so final' = final + d. On a level whose lower
// levels and base detail are untouched (the migration case: a base mesh imported and
// subdivided) final = P and final' = P + d, the extracted surface. The map's sample
// values are used as stored: no colour space conversion (an 8-bit map tagged sRGB is
// still read as v / 255), only the first channel of a scalar map and the first three of a
// vector map. Non-finite samples count as 0 and are counted.
//
// Corners whose tile has no image add nothing; a vertex none of whose corners has an
// image gets no offset, and is counted (verticesWithoutMap). A mesh without UVs, a level
// that is not current, a map with too few channels or two images for one tile are
// refused, with nothing computed.
//
// Cost: the target surface at level L (subdivision, angle-weighted normals and MikkTSpace
// tangents per triangle corner), as map extraction builds it, plus 12 bytes per corner;
// the result is a layer (about 13 bytes per vertex it moves, sculpt_layers.h).
//
// Threads: vertices are computed in batches on up to kMostParallelThreads threads, each
// vertex from read-only data and written by one thread, so the layer is bit-identical for
// any thread count. Cancellation and progress are checked between batches on the calling
// thread.

#include "bake/bake_maps.h"
#include "bake/vector_displacement.h"
#include "core/image/image.h"
#include "core/image/udim.h"
#include "core/multires/sculpt_layers.h"
#include "core/undo/layer_commands.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace cumadh {
class MultiresMesh;
}

namespace cumadh::bake {

enum class DisplacementKind : uint8_t { Scalar, Vector };

// One UDIM tile of the map: its image (1-4 channels of any sample type, top row first).
struct DisplacementTile {
    int udim = kFirstUdim;
    Image image;
};

struct DisplacementLayerSettings {
    DisplacementKind kind = DisplacementKind::Vector;
    VectorSpace space = VectorSpace::AbsoluteTangent; // Vector
    float midpoint = 0.0f;                            // 0 for float maps, 0.5 for most 8/16-bit maps
    float scale = 1.0f;
    std::size_t baseLevel = 0;       // the level the map was extracted against (extraction's target)
    std::size_t level = 1;           // the level the layer goes on (above baseLevel)
    bool smoothUVs = true;           // as at extraction ("Smooth Target UVs")
    Mat3 objectToWorld = kIdentity3; // World space
};

struct DisplacementLayerResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    SparseOffsets offsets;           // one per vertex of the level, in its tangent frames
    uint64_t movedVertices = 0;      // vertices with a non-zero offset
    uint64_t verticesWithoutMap = 0; // vertices whose corners all lie on tiles with no image
    uint64_t nonFiniteSamples = 0;   // texel samples that were NaN or infinite (read as 0)
    float largestOffset = 0.0f;      // the longest offset, in object units
};

// Computes the layer's offsets (see above). `mesh` is only read; levels baseLevel and
// level must be current.
DisplacementLayerResult displacementLayer(const MultiresMesh& mesh, std::span<const DisplacementTile> tiles,
                                          const DisplacementLayerSettings& settings,
                                          const BakeControl& control = {});

// The map's value at `uv` in tile `tile`: bilinear between texel centres, clamped at the
// border, `channels` (1 or 3) samples into `out`; non-finite samples read as 0 and add one
// each to `nonFinite`. Exposed for tests.
void sampleDisplacementTile(const DisplacementTile& tile, Vec2 uv, uint32_t channels, float* out,
                            uint64_t& nonFinite);

// The undoable command that puts the computed layer on top of the level's stack, visible,
// opacity 1 (core/undo/layer_commands.h, ADR-013): one step of the history, undone and
// redone bit for bit. redo() refuses (false, nothing changed) if the offsets were made for
// a level with another vertex count.
class ImportLayerCommand final : public LayerCommand {
  public:
    ImportLayerCommand(MultiresMesh& mesh, std::size_t level, std::string name, SparseOffsets offsets);
    // The new layer's id (valid after the first redo).
    uint32_t id() const { return m_id; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;

  private:
    std::optional<SculptLayer> m_held; // the layer, while not in the stack
    uint32_t m_id = kBaseDetail;
    uint32_t m_nextIdBefore = 1;
    std::size_t m_index = 0;
};

} // namespace cumadh::bake
