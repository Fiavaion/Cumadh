#include "bake/bake_image.h"

#include <algorithm>

namespace cre::bake {

BakeImage::BakeImage(UdimTile tileIn, uint32_t widthIn, uint32_t heightIn, uint32_t channelsIn)
    : tile(tileIn), width(widthIn), height(heightIn), channels(channelsIn),
      pixels(std::size_t{widthIn} * heightIn * channelsIn, 0.0f),
      coverage(std::size_t{widthIn} * heightIn, Coverage::Empty) {}

void padImage(BakeImage& image, uint32_t texels) {
    const int width = static_cast<int>(image.width);
    const int height = static_cast<int>(image.height);
    const uint32_t channels = image.channels;
    std::vector<float> sum(channels);
    for (uint32_t pass = 0; pass < texels; ++pass) {
        // The state before this pass: what every texel of the pass reads.
        const std::vector<Coverage> before = image.coverage;
        const std::vector<float> values = image.pixels;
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
                    image.pixels[index * channels + c] = sum[c] / static_cast<float>(count);
                }
                image.coverage[index] = Coverage::Padding;
                changed = true;
            }
        }
        if (!changed) {
            return;
        }
    }
}

} // namespace cre::bake
