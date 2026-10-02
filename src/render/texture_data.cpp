#include "render/texture_data.h"

#include "core/image/image.h"
#include "core/math/parallel_for.h"
#include "render/half.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace cre::render {
namespace {

float srgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float linearToSrgb(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

const std::array<float, 256>& srgbDecodeTable() {
    static const std::array<float, 256> table = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) {
            t[static_cast<std::size_t>(i)] = srgbToLinear(static_cast<float>(i) / 255.0f);
        }
        return t;
    }();
    return table;
}

uint8_t encodeSrgbByte(float linear) {
    return static_cast<uint8_t>(std::lround(linearToSrgb(linear) * 255.0f));
}

// RGBA floats of `image`, sRGB decoded if asked (8-bit samples through a table).
std::vector<float> rgbaFloats(const Image& image, bool decode) {
    const int channels = image.channels();
    const std::vector<uint8_t>* bytes = image.uint8Samples();
    const std::array<float, 256>& table = srgbDecodeTable();
    std::vector<float> rgba(static_cast<std::size_t>(image.width()) * image.height() * 4);
    parallelFor(static_cast<std::size_t>(image.height()), 64, [&](std::size_t begin, std::size_t end) {
        for (std::size_t y = begin; y < end; ++y) {
            const int row = static_cast<int>(y);
            for (int x = 0; x < image.width(); ++x) {
                // `colour`: a colour sample, which an sRGB tag encodes; alpha never is.
                const auto value = [&](int c, bool colour) {
                    if (bytes != nullptr) {
                        const uint8_t b = (*bytes)[image.index(x, row, c)];
                        return colour && decode ? table[b] : static_cast<float>(b) / 255.0f;
                    }
                    const float v = image.sample(x, row, c);
                    return colour && decode ? srgbToLinear(std::max(0.0f, v)) : v;
                };
                float* out = &rgba[(y * static_cast<std::size_t>(image.width()) + x) * 4];
                const float grey = value(0, true);
                out[0] = channels >= 3 ? value(0, true) : grey;
                out[1] = channels >= 3 ? value(1, true) : grey;
                out[2] = channels >= 3 ? value(2, true) : grey;
                out[3] = channels == 4 ? value(3, false) : channels == 2 ? value(1, false) : 1.0f;
            }
        }
    });
    return rgba;
}

// One 2 x 2 box step of a float RGBA level.
std::vector<float> halveFloats(const std::vector<float>& source, int width, int height, int& outWidth,
                               int& outHeight) {
    outWidth = std::max(1, width / 2);
    outHeight = std::max(1, height / 2);
    std::vector<float> result(static_cast<std::size_t>(outWidth) * outHeight * 4);
    const int w = outWidth;
    parallelFor(static_cast<std::size_t>(outHeight), 64, [&](std::size_t begin, std::size_t end) {
        for (std::size_t y = begin; y < end; ++y) {
            const int y0 = std::min(2 * static_cast<int>(y), height - 1);
            const int y1 = std::min(2 * static_cast<int>(y) + 1, height - 1);
            for (int x = 0; x < w; ++x) {
                const int x0 = std::min(2 * x, width - 1);
                const int x1 = std::min(2 * x + 1, width - 1);
                for (int c = 0; c < 4; ++c) {
                    const auto at = [&](int xx, int yy) {
                        return source[(static_cast<std::size_t>(yy) * width + xx) * 4 + c];
                    };
                    result[(y * static_cast<std::size_t>(w) + x) * 4 + c] =
                        0.25f * (at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1));
                }
            }
        }
    });
    return result;
}

std::vector<std::byte> halfBytes(const std::vector<float>& rgba) {
    std::vector<std::byte> bytes(rgba.size() * 2);
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        const uint16_t h = floatToHalf(rgba[i]);
        std::memcpy(bytes.data() + i * 2, &h, 2);
    }
    return bytes;
}

// 8-bit levels: values (unorm) or sRGB codes (averaged in linear light).
std::vector<std::byte> unorm8Bytes(const std::vector<float>& rgba, bool srgb) {
    std::vector<std::byte> bytes(rgba.size());
    for (std::size_t i = 0; i < rgba.size(); ++i) {
        const bool alpha = i % 4 == 3;
        const uint8_t value =
            srgb && !alpha ? encodeSrgbByte(rgba[i])
                           : static_cast<uint8_t>(std::lround(std::clamp(rgba[i], 0.0f, 1.0f) * 255.0f));
        bytes[i] = static_cast<std::byte>(value);
    }
    return bytes;
}

} // namespace

uint32_t texelBytes(TexelFormat format) { return format == TexelFormat::Rgba16Float ? 8 : 4; }

int mipLevelCount(int width, int height) {
    int levels = 1;
    while (width > 1 || height > 1) {
        width = std::max(1, width / 2);
        height = std::max(1, height / 2);
        ++levels;
    }
    return levels;
}

TextureData textureFromImage(const Image& image, bool decodeSrgb) {
    TextureData data;
    data.width = image.width();
    data.height = image.height();
    if (image.empty()) {
        return data;
    }
    const bool eightBit = image.type() == PixelType::UInt8;
    const bool srgb = decodeSrgb && image.colorSpace() == ColorSpace::Srgb;
    data.format =
        eightBit ? (srgb ? TexelFormat::Rgba8Srgb : TexelFormat::Rgba8Unorm) : TexelFormat::Rgba16Float;

    // Level 0 straight from the samples where they are 8-bit (bit for bit); everything
    // else and every smaller level through linear floats.
    std::vector<float> level = rgbaFloats(image, srgb);
    if (eightBit) {
        const std::vector<uint8_t>& samples = *image.uint8Samples();
        const int channels = image.channels();
        std::vector<std::byte> bytes(static_cast<std::size_t>(data.width) * data.height * 4);
        for (std::size_t p = 0; p < static_cast<std::size_t>(data.width) * data.height; ++p) {
            const uint8_t* in = &samples[p * static_cast<std::size_t>(channels)];
            const uint8_t grey = in[0];
            const uint8_t rgba[4] = {channels >= 3 ? in[0] : grey, channels >= 3 ? in[1] : grey,
                                     channels >= 3 ? in[2] : grey,
                                     channels == 4   ? in[3]
                                     : channels == 2 ? in[1]
                                                     : uint8_t{255}};
            std::memcpy(bytes.data() + p * 4, rgba, 4);
        }
        data.levels.push_back(std::move(bytes));
    } else {
        data.levels.push_back(halfBytes(level));
    }
    int width = data.width;
    int height = data.height;
    while (width > 1 || height > 1) {
        int nextWidth = 0;
        int nextHeight = 0;
        level = halveFloats(level, width, height, nextWidth, nextHeight);
        width = nextWidth;
        height = nextHeight;
        data.levels.push_back(eightBit ? unorm8Bytes(level, srgb) : halfBytes(level));
    }
    return data;
}

} // namespace cre::render
