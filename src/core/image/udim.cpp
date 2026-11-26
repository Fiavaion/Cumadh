#include "core/image/udim.h"

namespace cumadh {

std::optional<int> udimTile(int u, int v) {
    if (u < 0 || u >= kUdimRowLength || v < 0 || v > (kLastUdim - kFirstUdim) / kUdimRowLength) {
        return std::nullopt;
    }
    const int tile = kFirstUdim + u + kUdimRowLength * v;
    if (tile > kLastUdim) { // the last row stops at 9999 (u = 8)
        return std::nullopt;
    }
    return tile;
}

} // namespace cumadh
