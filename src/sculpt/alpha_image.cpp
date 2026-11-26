#include "sculpt/alpha_image.h"

#include <cmath>

namespace cumadh::sculpt {
namespace {

bool validSize(int width, int height, std::size_t count, std::string& error) {
    if (width < 1 || height < 1 || width > AlphaImage::kMaxSide || height > AlphaImage::kMaxSide) {
        error =
            "an alpha image must be 1 to " + std::to_string(AlphaImage::kMaxSide) + " pixels on each side";
        return false;
    }
    if (count != static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        error = "an alpha image of " + std::to_string(width) + " x " + std::to_string(height) + " needs " +
                std::to_string(static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) +
                " samples, not " + std::to_string(count);
        return false;
    }
    return true;
}

// One axis of a bilinear lookup: the two texel indices and the weight of the second.
struct Axis {
    int i0 = 0;
    int i1 = 0;
    float t = 0.0f;
};

// Texel coordinate c = u * size - 0.5, held to the edge texels.
Axis clampedAxis(float u, int size) {
    const float c = u * static_cast<float>(size) - 0.5f;
    if (c <= 0.0f) {
        return {0, 0, 0.0f};
    }
    const float last = static_cast<float>(size - 1);
    if (c >= last) {
        return {size - 1, size - 1, 0.0f};
    }
    const float base = std::floor(c);
    const int i0 = static_cast<int>(base);
    return {i0, i0 + 1, c - base};
}

// The same with u wrapped into [0, 1) and indices taken modulo size.
Axis tiledAxis(float u, int size) {
    const float wrapped = u - std::floor(u); // [0, 1], 1 only by rounding
    const float c = wrapped * static_cast<float>(size) - 0.5f;
    const float base = std::floor(c);
    int i0 = static_cast<int>(base) % size;
    if (i0 < 0) {
        i0 += size;
    }
    return {i0, (i0 + 1) % size, c - base};
}

} // namespace

std::optional<AlphaImage> AlphaImage::fromBytes(int width, int height, std::span<const uint8_t> samples,
                                                std::string& error) {
    if (!validSize(width, height, samples.size(), error)) {
        return std::nullopt;
    }
    AlphaImage image;
    image.m_width = width;
    image.m_height = height;
    image.m_texels.resize(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        image.m_texels[i] = static_cast<float>(samples[i]) / 255.0f;
    }
    return image;
}

std::optional<AlphaImage> AlphaImage::fromFloats(int width, int height, std::span<const float> samples,
                                                 std::string& error) {
    if (!validSize(width, height, samples.size(), error)) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (!(samples[i] >= 0.0f && samples[i] <= 1.0f)) { // also rejects NaN
            error = "alpha image sample " + std::to_string(i) + " is not in [0, 1]";
            return std::nullopt;
        }
    }
    AlphaImage image;
    image.m_width = width;
    image.m_height = height;
    image.m_texels.assign(samples.begin(), samples.end());
    return image;
}

float AlphaImage::sampleClamped(Vec2 uv) const {
    if (!(uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f)) {
        return 0.0f;
    }
    const Axis x = clampedAxis(uv.x, m_width);
    const Axis y = clampedAxis(uv.y, m_height);
    const float top = texel(x.i0, y.i0) + (texel(x.i1, y.i0) - texel(x.i0, y.i0)) * x.t;
    const float bottom = texel(x.i0, y.i1) + (texel(x.i1, y.i1) - texel(x.i0, y.i1)) * x.t;
    return top + (bottom - top) * y.t;
}

float AlphaImage::sampleTiled(Vec2 uv) const {
    if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
        return 0.0f;
    }
    const Axis x = tiledAxis(uv.x, m_width);
    const Axis y = tiledAxis(uv.y, m_height);
    const float top = texel(x.i0, y.i0) + (texel(x.i1, y.i0) - texel(x.i0, y.i0)) * x.t;
    const float bottom = texel(x.i0, y.i1) + (texel(x.i1, y.i1) - texel(x.i0, y.i1)) * x.t;
    return top + (bottom - top) * y.t;
}

} // namespace cumadh::sculpt
