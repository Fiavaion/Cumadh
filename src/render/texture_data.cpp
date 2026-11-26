#include "render/texture_data.h"

#include "core/image/image.h"
#include "core/math/parallel_for.h"
#include "render/half.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace cumadh::render {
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

} // namespace

uint8_t referenceSrgbByte(float linear) {
    return static_cast<uint8_t>(std::lround(linearToSrgb(linear) * 255.0f));
}

namespace {

// thresholds[k]: the smallest non-negative float that referenceSrgbByte takes to k + 1 or
// above, found by bisecting the floats' bit patterns (which order like the values for
// non-negative floats). The reference is non-decreasing, so counting the thresholds at or
// below a value gives its byte without a pow per texel: mip levels of an 8 k paint texture
// encode about 1.4 k texels per changed 64 x 64 block, three channels each.
const std::array<float, 255>& srgbThresholds() {
    static const std::array<float, 255> thresholds = [] {
        std::array<float, 255> t{};
        for (int k = 0; k < 255; ++k) {
            uint32_t low = 0;                              // 0.0f: below
            uint32_t high = std::bit_cast<uint32_t>(1.0f); // 1.0f encodes to 255: at or above
            while (high - low > 1) {
                const uint32_t middle = low + (high - low) / 2;
                if (referenceSrgbByte(std::bit_cast<float>(middle)) >= k + 1) {
                    high = middle;
                } else {
                    low = middle;
                }
            }
            t[static_cast<std::size_t>(k)] = std::bit_cast<float>(high);
        }
        return t;
    }();
    return thresholds;
}

} // namespace

const std::array<float, 256>& displaySrgbDecodeTable() { return srgbDecodeTable(); }

const std::array<float, 255>& displaySrgbThresholds() { return srgbThresholds(); }

uint8_t linearToSrgbByte(float linear) {
    if (!(linear >= 0.0f)) { // negative or NaN: as the formula has it
        return referenceSrgbByte(linear);
    }
    const std::array<float, 255>& t = srgbThresholds();
    return static_cast<uint8_t>(std::upper_bound(t.begin(), t.end(), linear) - t.begin());
}

namespace {

// RGBA floats of rows [rowBegin, rowEnd) of `image` into `rgba` (the whole image's
// array), sRGB decoded if asked (8-bit samples through a table). The one per-texel
// expression of the whole image and of a block.
void decodeRows(const Image& image, bool decode, std::vector<float>& rgba, std::size_t rowBegin,
                std::size_t rowEnd) {
    const int channels = image.channels();
    const std::vector<uint8_t>* bytes = image.uint8Samples();
    const std::array<float, 256>& table = srgbDecodeTable();
    for (std::size_t y = rowBegin; y < rowEnd; ++y) {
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
}

std::vector<float> rgbaFloats(const Image& image, bool decode) {
    std::vector<float> rgba(static_cast<std::size_t>(image.width()) * image.height() * 4);
    parallelFor(static_cast<std::size_t>(image.height()), 64,
                [&](std::size_t begin, std::size_t end) { decodeRows(image, decode, rgba, begin, end); });
    return rgba;
}

// Rows [rowBegin, rowEnd) of one 2 x 2 box step of a float RGBA level.
void halveRows(const std::vector<float>& source, int width, int height, std::vector<float>& result,
               int outWidth, std::size_t rowBegin, std::size_t rowEnd) {
    for (std::size_t y = rowBegin; y < rowEnd; ++y) {
        const int y0 = std::min(2 * static_cast<int>(y), height - 1);
        const int y1 = std::min(2 * static_cast<int>(y) + 1, height - 1);
        for (int x = 0; x < outWidth; ++x) {
            const int x0 = std::min(2 * x, width - 1);
            const int x1 = std::min(2 * x + 1, width - 1);
            for (int c = 0; c < 4; ++c) {
                const auto at = [&](int xx, int yy) {
                    return source[(static_cast<std::size_t>(yy) * width + xx) * 4 + c];
                };
                result[(y * static_cast<std::size_t>(outWidth) + x) * 4 + c] =
                    0.25f * (at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1));
            }
        }
    }
}

// One 2 x 2 box step of a float RGBA level; `parallel` false keeps it on this thread (a
// block's small levels).
std::vector<float> halveFloats(const std::vector<float>& source, int width, int height, int& outWidth,
                               int& outHeight, bool parallel = true) {
    outWidth = std::max(1, width / 2);
    outHeight = std::max(1, height / 2);
    std::vector<float> result(static_cast<std::size_t>(outWidth) * outHeight * 4);
    const int w = outWidth;
    if (!parallel) {
        halveRows(source, width, height, result, w, 0, static_cast<std::size_t>(outHeight));
        return result;
    }
    parallelFor(static_cast<std::size_t>(outHeight), 64, [&](std::size_t begin, std::size_t end) {
        halveRows(source, width, height, result, w, begin, end);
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
            srgb && !alpha ? linearToSrgbByte(rgba[i])
                           : static_cast<uint8_t>(std::lround(std::clamp(rgba[i], 0.0f, 1.0f) * 255.0f));
        bytes[i] = static_cast<std::byte>(value);
    }
    return bytes;
}

// An 8-bit image's level 0: its samples as RGBA bytes, unconverted (grey spread to RGB, a
// missing alpha 255).
std::vector<std::byte> eightBitLevel0(const Image& image) {
    const std::vector<uint8_t>& samples = *image.uint8Samples();
    const int channels = image.channels();
    const std::size_t texels = static_cast<std::size_t>(image.width()) * image.height();
    std::vector<std::byte> bytes(texels * 4);
    for (std::size_t p = 0; p < texels; ++p) {
        const uint8_t* in = &samples[p * static_cast<std::size_t>(channels)];
        const uint8_t grey = in[0];
        const uint8_t rgba[4] = {channels >= 3 ? in[0] : grey, channels >= 3 ? in[1] : grey,
                                 channels >= 3 ? in[2] : grey,
                                 channels == 4   ? in[3]
                                 : channels == 2 ? in[1]
                                                 : uint8_t{255}};
        std::memcpy(bytes.data() + p * 4, rgba, 4);
    }
    return bytes;
}

// A level's floats in the texture's format (textureFromImage's encoding of levels 1 and up).
std::vector<std::byte> encodeLevel(const std::vector<float>& rgba, TexelFormat format) {
    return format == TexelFormat::Rgba16Float ? halfBytes(rgba)
                                              : unorm8Bytes(rgba, format == TexelFormat::Rgba8Srgb);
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
    data.format = texelFormatFor(image.type(), image.colorSpace(), decodeSrgb);

    // Level 0 straight from the samples where they are 8-bit (bit for bit); everything
    // else and every smaller level through linear floats.
    std::vector<float> level = rgbaFloats(image, srgb);
    data.levels.push_back(eightBit ? eightBitLevel0(image) : halfBytes(level));
    int width = data.width;
    int height = data.height;
    while (width > 1 || height > 1) {
        int nextWidth = 0;
        int nextHeight = 0;
        level = halveFloats(level, width, height, nextWidth, nextHeight);
        width = nextWidth;
        height = nextHeight;
        data.levels.push_back(encodeLevel(level, data.format));
    }
    return data;
}

TexelFormat texelFormatFor(PixelType type, ColorSpace colorSpace, bool decodeSrgb) {
    if (type != PixelType::UInt8) {
        return TexelFormat::Rgba16Float;
    }
    return decodeSrgb && colorSpace == ColorSpace::Srgb ? TexelFormat::Rgba8Srgb : TexelFormat::Rgba8Unorm;
}

void blockLevels(const Image& block, int blockX, int blockY, bool decodeSrgb, std::vector<TextureRegion>& out,
                 std::array<float, 4>& top) {
    const TexelFormat format = texelFormatFor(block.type(), block.colorSpace(), decodeSrgb);
    const bool srgb = decodeSrgb && block.colorSpace() == ColorSpace::Srgb;
    std::vector<float> level(static_cast<std::size_t>(kTextureBlock) * kTextureBlock * 4);
    decodeRows(block, srgb, level, 0, static_cast<std::size_t>(kTextureBlock));
    int size = kTextureBlock;
    out.push_back({0, blockX * size, blockY * size, size, size,
                   block.type() == PixelType::UInt8 ? eightBitLevel0(block) : halfBytes(level)});
    for (int k = 1; size > 1; ++k) {
        int next = 0;
        int nextHeight = 0;
        level = halveFloats(level, size, size, next, nextHeight, false);
        size = next;
        out.push_back({k, blockX * size, blockY * size, size, size, encodeLevel(level, format)});
    }
    std::copy(level.begin(), level.end(), top.begin());
}

BlockPyramid::BlockPyramid(int side, TexelFormat format) : m_side(side), m_format(format) {
    for (int n = std::max(1, side / kTextureBlock);; n /= 2) {
        m_levels.emplace_back(static_cast<std::size_t>(n) * n * 4, 0.0f);
        if (n == 1) {
            break;
        }
    }
}

void BlockPyramid::setTop(int bx, int by, const std::array<float, 4>& top) {
    const int n = std::max(1, m_side / kTextureBlock);
    std::copy(top.begin(), top.end(), m_levels[0].begin() + (static_cast<std::size_t>(by) * n + bx) * 4);
    m_dirty.emplace(bx, by);
}

void BlockPyramid::takeRegions(std::vector<TextureRegion>& out) {
    // The level index of m_levels[0] in the whole texture: a block's 1 x 1 level.
    int blockTopLevel = 0;
    for (int s = kTextureBlock; s > 1; s /= 2) {
        ++blockTopLevel;
    }
    std::set<std::pair<int, int>> dirty;
    dirty.swap(m_dirty);
    int n = std::max(1, m_side / kTextureBlock);
    for (std::size_t k = 1; k < m_levels.size(); ++k) {
        std::set<std::pair<int, int>> parents;
        for (const auto& [x, y] : dirty) {
            parents.emplace(x / 2, y / 2);
        }
        const std::vector<float>& below = m_levels[k - 1];
        std::vector<float>& level = m_levels[k];
        const int width = n;
        n = std::max(1, n / 2);
        for (const auto& [x, y] : parents) {
            // As halveRows: the same four values in the same order (sizes are powers of two).
            float* texel = &level[(static_cast<std::size_t>(y) * n + x) * 4];
            for (int c = 0; c < 4; ++c) {
                const auto at = [&](int xx, int yy) {
                    return below[(static_cast<std::size_t>(yy) * width + xx) * 4 + c];
                };
                texel[c] = 0.25f * (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) +
                                    at(2 * x + 1, 2 * y + 1));
            }
            std::vector<float> one(texel, texel + 4);
            out.push_back({blockTopLevel + static_cast<int>(k), x, y, 1, 1, encodeLevel(one, m_format)});
        }
        dirty.swap(parents);
    }
}

} // namespace cumadh::render
