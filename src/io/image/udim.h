#pragma once

// UDIM tiles: one image per unit square of UV space (PRD M4 "UDIM aware", "UDIM output";
// MUDBOX_PARITY §6 "UDIM output").
//
// The tile of the square [u, u + 1) x [v, v + 1) is numbered 1001 + u + 10 v, for
// u = 0 .. 9 and v = 0 .. 899: ten tiles per row, rows upwards, numbers 1001 .. 9999
// (four digits, so the last row ends at u = 8).
// A tile set is named by a pattern with the token "<UDIM>" in its file name, the
// convention Mari, Maya, Arnold, Blender and Substance read: `skin.<UDIM>.exr` names
// skin.1001.exr, skin.1002.exr, ...
//
// No file is read here beyond listing a folder; images are read by image_io.h.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cre::io {

inline constexpr std::string_view kUdimToken = "<UDIM>";
inline constexpr int kFirstUdim = 1001;
inline constexpr int kLastUdim = 9999;

struct UdimCoordinates {
    int u = 0; // 0 .. 9 (0 .. 8 in row 899)
    int v = 0; // 0 .. 899

    friend bool operator==(const UdimCoordinates&, const UdimCoordinates&) = default;
};

// The tile number of square (u, v), or nothing if it is not 1001 .. 9999 (u 0 .. 9,
// v 0 .. 899, and not past 9999).
std::optional<int> udimTile(int u, int v);
// The square of tile `tile`, or nothing if it is not 1001 .. 9999.
std::optional<UdimCoordinates> udimCoordinates(int tile);

// Whether the file name of `pattern` holds the token exactly once.
bool isUdimPattern(const std::filesystem::path& pattern);
// `pattern` with the token in its file name replaced by the tile's four digits. The
// pattern must be a UDIM pattern and the tile valid.
std::filesystem::path udimTilePath(const std::filesystem::path& pattern, int tile);

struct UdimTileFile {
    int tile = 0;
    std::filesystem::path path;
};

// The files of the tile set `pattern` that exist: the regular files in the pattern's
// folder whose names are the pattern's with four digits 1001 .. 9999 in place of the
// token (compared byte for byte, so `skin.1001.EXR` is not a tile of `skin.<UDIM>.exr`),
// ascending by tile. Fails (with `error`) if `pattern` is not a UDIM pattern or its
// folder cannot be listed; a folder with no tiles gives an empty list.
std::optional<std::vector<UdimTileFile>> findUdimTiles(const std::filesystem::path& pattern,
                                                       std::string& error);

} // namespace cre::io
