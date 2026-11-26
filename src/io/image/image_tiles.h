#pragma once

// Reading a map that may be one image or a UDIM tile set, within a memory budget: what
// Displacement Map -> Sculpt Layer reads (src/bake/displacement_layer.h, ADR-031;
// MUDBOX_PARITY §6). The tile numbering is core's (core/image/udim.h), tile set names are
// udim.h's, and each file is read by image_io.h.
//
// `path` is either one image file, which covers tile 1001, or a pattern with the token
// "<UDIM>" in its file name (udim.h), whose every existing tile is read, ascending.
//
// Memory: before any pixels are read, every file's header is opened and the samples the
// images will take are added up (as image_io.h holds them: 8 and 16-bit files as
// integers, everything else as 32-bit floats). If the sum exceeds `byteBudget`, nothing
// is read and the error says how much the map needs. Image's own limits (32 768 pixels a
// side, 4 GiB per image) still apply to each tile, so a corrupt header cannot claim more.

#include "core/image/image.h"
#include "core/image/udim.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cumadh::io {

struct ImageTile {
    int udim = kFirstUdim;
    Image image;
};

struct ImageTilesResult {
    std::vector<ImageTile> tiles; // ascending by tile
    uint64_t bytes = 0;           // the samples the tiles hold (or would have held)
    std::string error;            // empty on success; otherwise a message a user can act on

    bool ok() const { return error.empty(); }
};

ImageTilesResult readImageTiles(const std::filesystem::path& path, uint64_t byteBudget = Image::kMaxBytes);

} // namespace cumadh::io
