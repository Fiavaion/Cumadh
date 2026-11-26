#include "bake/baked_tile.h"

#include <algorithm>
#include <new>
#include <utility>

namespace cumadh::bake {

std::optional<BakedTile> BakedTile::create(UdimCoordinates tile, uint32_t width, uint32_t height,
                                           uint32_t channels, std::string& error) {
    std::optional<Image> image = Image::create(static_cast<int>(width), static_cast<int>(height),
                                               static_cast<int>(channels), PixelType::Float32, error);
    if (!image) {
        return std::nullopt;
    }
    BakedTile baked;
    baked.tile = tile;
    baked.image = std::move(*image);
    try {
        baked.coverage.assign(std::size_t{width} * height, Coverage::Empty);
    } catch (const std::bad_alloc&) {
        error = "not enough memory for a " + std::to_string(width) + " x " + std::to_string(height) + " tile";
        return std::nullopt;
    }
    return baked;
}

void padTile(BakedTile& tile, uint32_t texels) {
    const int width = static_cast<int>(tile.width());
    const int height = static_cast<int>(tile.height());
    const uint32_t channels = tile.channels();
    std::vector<float>& pixels = tile.pixels();
    std::vector<float> sum(channels);
    for (uint32_t pass = 0; pass < texels; ++pass) {
        // The state before this pass: what every texel of the pass reads.
        const std::vector<Coverage> before = tile.coverage;
        const std::vector<float> values = tile.pixels();
        bool changed = false;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t index = std::size_t(y) * width + x;
                if (before[index] != Coverage::Empty) {
                    continue;
                }
                std::fill(sum.begin(), sum.end(), 0.0f);
                uint32_t count = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx;
                        const int ny = y + dy;
                        if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 || nx >= width || ny >= height) {
                            continue;
                        }
                        const std::size_t neighbour = std::size_t(ny) * width + nx;
                        if (before[neighbour] == Coverage::Empty) {
                            continue;
                        }
                        for (uint32_t c = 0; c < channels; ++c) {
                            sum[c] += values[neighbour * channels + c];
                        }
                        ++count;
                    }
                }
                if (count == 0) {
                    continue;
                }
                for (uint32_t c = 0; c < channels; ++c) {
                    pixels[index * channels + c] = sum[c] / static_cast<float>(count);
                }
                tile.coverage[index] = Coverage::Padding;
                changed = true;
            }
        }
        if (!changed) {
            return;
        }
    }
}

} // namespace cumadh::bake
