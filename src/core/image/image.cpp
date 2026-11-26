#include "core/image/image.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <string>

namespace cumadh {
namespace {

template <typename T>
T quantise(float value) {
    constexpr float kMax = static_cast<float>(std::numeric_limits<T>::max());
    if (!(value > 0.0f)) { // also NaN
        return 0;
    }
    if (value >= 1.0f) {
        return std::numeric_limits<T>::max();
    }
    return static_cast<T>(std::lround(value * kMax));
}

} // namespace

std::size_t bytesPerSample(PixelType type) {
    switch (type) {
    case PixelType::UInt8: return 1;
    case PixelType::UInt16: return 2;
    case PixelType::Float32: return 4;
    }
    return 0;
}

const char* pixelTypeName(PixelType type) {
    switch (type) {
    case PixelType::UInt8: return "8-bit";
    case PixelType::UInt16: return "16-bit";
    case PixelType::Float32: return "32-bit float";
    }
    return "unknown";
}

std::optional<Image> Image::create(int width, int height, int channels, PixelType type, std::string& error,
                                   ColorSpace colorSpace) {
    if (width < 1 || height < 1 || width > kMaxSide || height > kMaxSide) {
        error = "an image must be 1 to " + std::to_string(kMaxSide) + " pixels on each side (this one is " +
                std::to_string(width) + " x " + std::to_string(height) + ")";
        return std::nullopt;
    }
    if (channels < 1 || channels > kMaxChannels) {
        error = "an image must have 1 to 4 channels (this one has " + std::to_string(channels) + ")";
        return std::nullopt;
    }
    const uint64_t samples = uint64_t(width) * uint64_t(height) * uint64_t(channels);
    if (samples * bytesPerSample(type) > kMaxBytes) {
        error = "the image is too large (" + std::to_string(width) + " x " + std::to_string(height) + " x " +
                std::to_string(channels) + " " + pixelTypeName(type) + " samples is over 4 GiB)";
        return std::nullopt;
    }
    Image image;
    try {
        switch (type) {
        case PixelType::UInt8: image.m_samples = std::vector<uint8_t>(samples, 0); break;
        case PixelType::UInt16: image.m_samples = std::vector<uint16_t>(samples, 0); break;
        case PixelType::Float32: image.m_samples = std::vector<float>(samples, 0.0f); break;
        }
    } catch (const std::bad_alloc&) {
        error =
            "not enough memory for a " + std::to_string(width) + " x " + std::to_string(height) + " image";
        return std::nullopt;
    }
    image.m_width = width;
    image.m_height = height;
    image.m_channels = channels;
    image.m_colorSpace = colorSpace;
    return image;
}

PixelType Image::type() const {
    switch (m_samples.index()) {
    case 0: return PixelType::UInt8;
    case 1: return PixelType::UInt16;
    default: return PixelType::Float32;
    }
}

const void* Image::data() const {
    return std::visit([](const auto& samples) -> const void* { return samples.data(); }, m_samples);
}

void* Image::data() {
    return std::visit([](auto& samples) -> void* { return samples.data(); }, m_samples);
}

float Image::sample(int x, int y, int c) const {
    const std::size_t i = index(x, y, c);
    if (const auto* bytes = uint8Samples()) {
        return static_cast<float>((*bytes)[i]) / 255.0f;
    }
    if (const auto* words = uint16Samples()) {
        return static_cast<float>((*words)[i]) / 65535.0f;
    }
    return (*floatSamples())[i];
}

void Image::setSample(int x, int y, int c, float value) {
    const std::size_t i = index(x, y, c);
    if (auto* bytes = uint8Samples()) {
        (*bytes)[i] = quantise<uint8_t>(value);
    } else if (auto* words = uint16Samples()) {
        (*words)[i] = quantise<uint16_t>(value);
    } else {
        (*floatSamples())[i] = value;
    }
}

std::optional<Image> Image::converted(PixelType type, std::string& error) const {
    if (empty()) {
        return Image{};
    }
    std::optional<Image> result = create(m_width, m_height, m_channels, type, error, m_colorSpace);
    if (!result) {
        return std::nullopt;
    }
    for (int y = 0; y < m_height; ++y) {
        for (int x = 0; x < m_width; ++x) {
            for (int c = 0; c < m_channels; ++c) {
                result->setSample(x, y, c, sample(x, y, c));
            }
        }
    }
    return result;
}

bool operator==(const Image& a, const Image& b) {
    if (a.m_width != b.m_width || a.m_height != b.m_height || a.m_channels != b.m_channels ||
        a.m_colorSpace != b.m_colorSpace || a.m_samples.index() != b.m_samples.index()) {
        return false;
    }
    // Bits, not values: -0 and +0 differ, and a NaN equals the same NaN.
    return a.sampleCount() == 0 ||
           std::memcmp(a.data(), b.data(), a.sampleCount() * bytesPerSample(a.type())) == 0;
}

} // namespace cumadh
