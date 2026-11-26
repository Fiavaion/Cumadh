#pragma once

// Reading fixed-size numbers from a byte buffer in a stated byte order, for the binary
// PLY and STL readers. memcpy + bit_cast keeps this free of alignment and aliasing
// problems, and it works on big-endian hosts too.

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace cumadh::io::detail {

// Precondition: `bytes` points at at least sizeof(T) readable bytes.
template <typename T>
T loadScalar(const char* bytes, std::endian order) {
    std::array<char, sizeof(T)> buffer;
    std::memcpy(buffer.data(), bytes, sizeof(T));
    if (order != std::endian::native) {
        std::reverse(buffer.begin(), buffer.end());
    }
    return std::bit_cast<T>(buffer);
}

} // namespace cumadh::io::detail
