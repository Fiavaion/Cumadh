#pragma once

// Packing finished charts into UDIM tiles with a margin (PRD M5 "packing with margin, UDIM
// distribution"; ADR-025), by xatlas's own packer (its UV-mesh mode: charts given as UV
// triangles, moved, turned and scaled as wholes, never reshaped beyond xatlas's sub-texel
// fit to whole texels).
//
// Every chart gets the same texel density. The density is searched for: the highest at
// which the charts fit in `tiles` tiles of `resolution` texels, so asking for more tiles
// gives each chart more texels, the way UV Master's and Mudbox's UDIM layouts spread a
// model over tiles.

#include "core/math/vec.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cumadh::uv {

struct PackInput {
    std::vector<Vec2> uvs;                // chart vertices, in any one scale for all charts
    std::vector<uint32_t> triangles;      // three indices into `uvs` per triangle
    std::vector<uint32_t> triangleCharts; // per triangle: its chart (a vertex is in one chart)
};

struct PackSettings {
    int resolution = 2048; // texels per tile side
    int margin = 4;        // texels kept free between charts at `resolution`
    int tiles = 1;         // tiles to fill, 1001 upwards
    bool rotate = true;    // charts may be turned (false keeps their axes, for symmetry)
};

struct Packed {
    std::vector<Vec2> uvs;  // per input vertex, inside its tile's unit square [0, 1]^2
    std::vector<int> tiles; // per input vertex: its tile, 0 = 1001, 1 = 1002, ...
    int tilesUsed = 0;
    float texelsPerUnit = 0.0f; // the density found, per input unit
    std::string error;
    bool cancelled = false;
};

// `progress` gets 0..1 and returns false to cancel (may be null).
Packed packCharts(const PackInput& input, const PackSettings& settings,
                  const std::function<bool(double)>& progress);

// xatlas's padding, in texels per chart side, for a margin between charts.
int paddingForMargin(int margin);

} // namespace cumadh::uv
