#include "paint/tile.h"

#include <algorithm>
#include <cstring>

namespace cumadh::paint {
namespace {

template <typename T>
bool allZeroBits(const std::vector<T>& samples) {
    // Compare bit patterns, not values: a float -0.0 is not "never painted".
    for (const T& s : samples) {
        T zero{};
        if (std::memcmp(&s, &zero, sizeof(T)) != 0) {
            return false;
        }
    }
    return true;
}

} // namespace

Tile::Tile(const TextureFormat& format) : m_format(format) {
    switch (format.type) {
    case PixelType::UInt8: m_u8.assign(sampleCount(), 0); break;
    case PixelType::UInt16: m_u16.assign(sampleCount(), 0); break;
    case PixelType::Float32: m_f32.assign(sampleCount(), 0.0f); break;
    }
}

bool Tile::isZero() const {
    switch (m_format.type) {
    case PixelType::UInt8: return allZeroBits(m_u8);
    case PixelType::UInt16: return allZeroBits(m_u16);
    case PixelType::Float32: return allZeroBits(m_f32);
    }
    return true;
}

std::size_t Tile::byteSize() const {
    return sizeof(Tile) + m_u8.capacity() + m_u16.capacity() * sizeof(uint16_t) +
           m_f32.capacity() * sizeof(float);
}

bool operator==(const Tile& a, const Tile& b) {
    if (a.m_format != b.m_format) {
        return false;
    }
    switch (a.m_format.type) {
    case PixelType::UInt8: return a.m_u8 == b.m_u8;
    case PixelType::UInt16: return a.m_u16 == b.m_u16;
    case PixelType::Float32:
        return std::memcmp(a.m_f32.data(), b.m_f32.data(), a.m_f32.size() * sizeof(float)) == 0;
    }
    return true;
}

bool sameContent(const Tile* a, const Tile* b) {
    if (a == nullptr && b == nullptr) {
        return true;
    }
    if (a == nullptr) {
        return b->isZero();
    }
    if (b == nullptr) {
        return a->isZero();
    }
    return *a == *b;
}

} // namespace cumadh::paint
