#pragma once

// One 64 x 64 tile of a paint texture (ADR-019): the unit of allocation, compositing,
// undo and GPU upload.
//
// Texels are row-major, top row first (as cumadh::Image), `channels` interleaved samples
// each in the texture's sample type. A new tile is all zero: transparent, no paint.
// load() and store() go through the format's decode and encode (texture_format.h).
//
// Equality is by bits: two tiles are equal when every sample has the same bit pattern
// (so a float -0.0 differs from +0.0, which is what "bit-exact" asks for).

#include "paint/texture_format.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace cumadh::paint {

inline constexpr int kTileSide = 64;
inline constexpr int kTileTexels = kTileSide * kTileSide;

class Tile {
  public:
    explicit Tile(const TextureFormat& format);

    const TextureFormat& format() const { return m_format; }
    std::size_t sampleCount() const { return static_cast<std::size_t>(kTileTexels) * channels(); }
    std::size_t channels() const { return static_cast<std::size_t>(m_format.channels); }

    // Texel `texel` (y x kTileSide + x) decoded to linear colour and alpha.
    Rgba load(int texel) const;
    // Encodes `value` into texel `texel`.
    void store(int texel, const Rgba& value);

    // Whether every sample's bits are zero (the state of a tile never painted).
    bool isZero() const;
    // The bytes this tile holds (object and samples).
    std::size_t byteSize() const;

    // The samples in their own type; null unless the tile holds that type.
    std::vector<uint8_t>* uint8Samples() { return m_format.type == PixelType::UInt8 ? &m_u8 : nullptr; }
    const std::vector<uint8_t>* uint8Samples() const {
        return m_format.type == PixelType::UInt8 ? &m_u8 : nullptr;
    }
    std::vector<uint16_t>* uint16Samples() { return m_format.type == PixelType::UInt16 ? &m_u16 : nullptr; }
    const std::vector<uint16_t>* uint16Samples() const {
        return m_format.type == PixelType::UInt16 ? &m_u16 : nullptr;
    }
    std::vector<float>* floatSamples() { return m_format.type == PixelType::Float32 ? &m_f32 : nullptr; }
    const std::vector<float>* floatSamples() const {
        return m_format.type == PixelType::Float32 ? &m_f32 : nullptr;
    }

    friend bool operator==(const Tile& a, const Tile& b);

  private:
    TextureFormat m_format;
    // Exactly one of these holds sampleCount() samples: the one of m_format.type.
    std::vector<uint8_t> m_u8;
    std::vector<uint16_t> m_u16;
    std::vector<float> m_f32;
};

// load() and store() are inline: they run once or twice per texel a dab reaches.
inline Rgba Tile::load(int texel) const {
    const std::size_t first = static_cast<std::size_t>(texel) * channels();
    const std::size_t alpha = first + channels() - 1;
    Rgba out;
    switch (m_format.type) {
    case PixelType::UInt8:
        if (m_format.colorSpace == ColorSpace::Srgb) {
            out.r = srgbCodeToLinear(m_u8[first]);
            if (m_format.channels == 4) {
                out.g = srgbCodeToLinear(m_u8[first + 1]);
                out.b = srgbCodeToLinear(m_u8[first + 2]);
            }
        } else {
            out.r = static_cast<float>(m_u8[first]) / 255.0f;
            if (m_format.channels == 4) {
                out.g = static_cast<float>(m_u8[first + 1]) / 255.0f;
                out.b = static_cast<float>(m_u8[first + 2]) / 255.0f;
            }
        }
        out.a = static_cast<float>(m_u8[alpha]) / 255.0f;
        break;
    case PixelType::UInt16:
        out.r = static_cast<float>(m_u16[first]) / 65535.0f;
        if (m_format.channels == 4) {
            out.g = static_cast<float>(m_u16[first + 1]) / 65535.0f;
            out.b = static_cast<float>(m_u16[first + 2]) / 65535.0f;
        }
        out.a = static_cast<float>(m_u16[alpha]) / 65535.0f;
        break;
    case PixelType::Float32:
        out.r = m_f32[first];
        if (m_format.channels == 4) {
            out.g = m_f32[first + 1];
            out.b = m_f32[first + 2];
        }
        out.a = m_f32[alpha];
        break;
    }
    if (m_format.channels == 2) {
        out.g = out.r;
        out.b = out.r;
    }
    return out;
}

inline void Tile::store(int texel, const Rgba& value) {
    const std::size_t first = static_cast<std::size_t>(texel) * channels();
    const std::size_t alpha = first + channels() - 1;
    const bool rgb = m_format.channels == 4;
    switch (m_format.type) {
    case PixelType::UInt8:
        if (m_format.colorSpace == ColorSpace::Srgb) {
            m_u8[first] = linearToSrgbCode(value.r);
            if (rgb) {
                m_u8[first + 1] = linearToSrgbCode(value.g);
                m_u8[first + 2] = linearToSrgbCode(value.b);
            }
        } else {
            m_u8[first] = unitToUInt8(value.r);
            if (rgb) {
                m_u8[first + 1] = unitToUInt8(value.g);
                m_u8[first + 2] = unitToUInt8(value.b);
            }
        }
        m_u8[alpha] = unitToUInt8(value.a);
        break;
    case PixelType::UInt16:
        m_u16[first] = unitToUInt16(value.r);
        if (rgb) {
            m_u16[first + 1] = unitToUInt16(value.g);
            m_u16[first + 2] = unitToUInt16(value.b);
        }
        m_u16[alpha] = unitToUInt16(value.a);
        break;
    case PixelType::Float32:
        m_f32[first] = value.r;
        if (rgb) {
            m_f32[first + 1] = value.g;
            m_f32[first + 2] = value.b;
        }
        m_f32[alpha] = value.a;
        break;
    }
}

// Whether two optional tiles hold the same texture content: a missing tile equals an
// all-zero one (a tile undo wrote back to zero is the same paint as one never written).
bool sameContent(const Tile* a, const Tile* b);

} // namespace cumadh::paint
