#pragma once

// UDIM tile numbers: one tile per unit square of UV space (PRD M4 "UDIM aware", "UDIM
// output"; MUDBOX_PARITY §6 "UDIM per tile", §9 "UDIM tiles"; ADR-015). The one home of
// the numbering, which io (tile file names), bake (one image per tile) and paint (one
// texture per tile) all use.
//
// The tile of the square [u, u + 1) x [v, v + 1) is numbered 1001 + u + 10 v, for
// u = 0 .. 9 and v = 0 .. 899: ten tiles per row, rows upwards, numbers 1001 .. 9999
// (four digits, so the last row ends at u = 8), the Mari convention every renderer reads.

#include <optional>

namespace cumadh {

inline constexpr int kFirstUdim = 1001;
inline constexpr int kLastUdim = 9999;
inline constexpr int kUdimRowLength = 10;

struct UdimCoordinates {
    int u = 0; // 0 .. 9 (0 .. 8 in row 899)
    int v = 0; // 0 .. 899

    // The tile's number, 1001 + u + 10 v (for coordinates udimTile accepts).
    int number() const { return kFirstUdim + u + kUdimRowLength * v; }

    friend bool operator==(const UdimCoordinates&, const UdimCoordinates&) = default;
};

// Whether `tile` is a tile number, 1001 .. 9999.
inline bool validUdim(int tile) { return tile >= kFirstUdim && tile <= kLastUdim; }

// The tile number of square (u, v), or nothing if it is not 1001 .. 9999 (u 0 .. 9,
// v 0 .. 899, and not past 9999).
std::optional<int> udimTile(int u, int v);
// The square of tile `tile`, or nothing if it is not 1001 .. 9999. Inline: paint asks it
// per texel.
inline std::optional<UdimCoordinates> udimCoordinates(int tile) {
    if (!validUdim(tile)) {
        return std::nullopt;
    }
    return UdimCoordinates{(tile - kFirstUdim) % kUdimRowLength, (tile - kFirstUdim) / kUdimRowLength};
}

} // namespace cumadh
