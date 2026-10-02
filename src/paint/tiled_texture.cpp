#include "paint/tiled_texture.h"

#include <stdexcept>
#include <string>

namespace cre::paint {

bool validUdim(int udim) { return udim >= kFirstUdim && udim <= kLastUdim; }

int udimOfCell(int u, int v) {
    if (u < 0 || u > 9 || v < 0) {
        return 0;
    }
    const int udim = kFirstUdim + u + 10 * v;
    return validUdim(udim) ? udim : 0;
}

TiledTexture::TiledTexture(const TextureFormat& format, int side) : m_format(format), m_side(side) {
    std::string error;
    if (!validFormat(format, error) || !validSide(side)) {
        throw std::invalid_argument("TiledTexture: " + (error.empty() ? "side out of range" : error));
    }
}

bool TiledTexture::validSide(int side) {
    return side >= kMinSide && side <= kMaxSide && (side & (side - 1)) == 0;
}

std::vector<std::unique_ptr<Tile>>* TiledTexture::grid(int udim) {
    const auto it = m_udims.find(udim);
    return it == m_udims.end() ? nullptr : &it->second;
}

const std::vector<std::unique_ptr<Tile>>* TiledTexture::grid(int udim) const {
    const auto it = m_udims.find(udim);
    return it == m_udims.end() ? nullptr : &it->second;
}

const Tile* TiledTexture::find(TileKey key) const {
    const auto* tiles = grid(key.udim);
    return tiles == nullptr || key.index >= tiles->size() ? nullptr : (*tiles)[key.index].get();
}

Tile* TiledTexture::find(TileKey key) {
    auto* tiles = grid(key.udim);
    return tiles == nullptr || key.index >= tiles->size() ? nullptr : (*tiles)[key.index].get();
}

Tile& TiledTexture::obtain(TileKey key) {
    if (!validUdim(key.udim) || key.index >= tilesPerUdim()) {
        throw std::out_of_range("TiledTexture::obtain: no such tile");
    }
    auto& tiles = m_udims[key.udim];
    if (tiles.empty()) {
        tiles.resize(tilesPerUdim());
    }
    std::unique_ptr<Tile>& tile = tiles[key.index];
    if (!tile) {
        tile = std::make_unique<Tile>(m_format);
    }
    return *tile;
}

void TiledTexture::put(TileKey key, const Tile* tile) {
    if (tile == nullptr) {
        if (auto* tiles = grid(key.udim); tiles != nullptr && key.index < tiles->size()) {
            (*tiles)[key.index].reset();
        }
        return;
    }
    obtain(key) = *tile;
}

std::vector<TileKey> TiledTexture::keys() const {
    std::vector<TileKey> out;
    for (const auto& [udim, tiles] : m_udims) {
        for (uint32_t i = 0; i < tiles.size(); ++i) {
            if (tiles[i]) {
                out.push_back({udim, i});
            }
        }
    }
    return out;
}

std::vector<int> TiledTexture::udims() const {
    std::vector<int> out;
    for (const auto& [udim, tiles] : m_udims) {
        for (const auto& tile : tiles) {
            if (tile) {
                out.push_back(udim);
                break;
            }
        }
    }
    return out;
}

std::size_t TiledTexture::byteSize() const {
    std::size_t bytes = sizeof(TiledTexture);
    for (const auto& [udim, tiles] : m_udims) {
        bytes += tiles.capacity() * sizeof(std::unique_ptr<Tile>);
        for (const auto& tile : tiles) {
            bytes += tile ? tile->byteSize() : 0;
        }
    }
    return bytes;
}

Rgba TiledTexture::texel(int udim, int x, int y) const {
    const int tx = x / kTileSide;
    const int ty = y / kTileSide;
    const Tile* tile = find({udim, static_cast<uint32_t>(ty * tilesPerSide() + tx)});
    if (tile == nullptr) {
        return {};
    }
    return tile->load((y % kTileSide) * kTileSide + x % kTileSide);
}

bool sameContent(const TiledTexture& a, const TiledTexture& b) {
    if (a.m_format != b.m_format || a.m_side != b.m_side) {
        return false;
    }
    std::vector<TileKey> keys = a.keys();
    const std::vector<TileKey> other = b.keys();
    keys.insert(keys.end(), other.begin(), other.end());
    for (const TileKey& key : keys) {
        if (!sameContent(a.find(key), b.find(key))) {
            return false;
        }
    }
    return true;
}

} // namespace cre::paint
