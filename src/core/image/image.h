#pragma once

// An image in memory: what paint layers, baked maps and image alphas are held as (PRD
// M4; ARCHITECTURE ADR-015).
//
// The core holds images but never decodes or encodes a file: that is io/image
// (OpenImageIO), which the core and the engines may not include. Bake and paint work
// on this type and hand it to io to read or write.
//
// Layout: `width` x `height` pixels, row-major with the top row first, each pixel
// `channels` (1-4) interleaved samples of one type: 8-bit or 16-bit unsigned integers
// (0 .. max means 0 .. 1) or 32-bit floats (any value). Channel order is the file's:
// grey; grey + alpha; RGB; RGBA. A half-float EXR is held as 32-bit floats (every half
// value is exactly a float); the half is a choice made when writing (io/image).
//
// The colour space says how the samples are meant: linear values, or sRGB-encoded
// ones (what 8-bit colour images usually hold). It is a tag carried to and from files;
// nothing here converts between the two.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cumadh {

enum class PixelType : uint8_t { UInt8, UInt16, Float32 };
enum class ColorSpace : uint8_t { Linear, Srgb };

std::size_t bytesPerSample(PixelType type);
const char* pixelTypeName(PixelType type);

class Image {
  public:
    // A UDIM tile of 32768 x 32768 is about the largest anyone paints; four 32-bit
    // channels of 16384 x 16384 are 4 GiB. Larger images are refused, so a corrupt
    // header cannot make a reader allocate without bound.
    static constexpr int kMaxSide = 32768;
    static constexpr int kMaxChannels = 4;
    static constexpr uint64_t kMaxBytes = uint64_t{1} << 32;

    // An empty image (0 x 0, no samples).
    Image() = default;

    // A new image with every sample 0. Fails (with `error`) unless 1 <= width, height
    // <= kMaxSide, 1 <= channels <= kMaxChannels and the samples fit in kMaxBytes, or
    // if the memory cannot be had.
    static std::optional<Image> create(int width, int height, int channels, PixelType type,
                                       std::string& error, ColorSpace colorSpace = ColorSpace::Linear);

    bool empty() const { return m_width == 0; }
    int width() const { return m_width; }
    int height() const { return m_height; }
    int channels() const { return m_channels; }
    PixelType type() const;
    ColorSpace colorSpace() const { return m_colorSpace; }
    void setColorSpace(ColorSpace colorSpace) { m_colorSpace = colorSpace; }

    std::size_t sampleCount() const {
        return static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height) *
               static_cast<std::size_t>(m_channels);
    }
    // Index of sample (x, y, c) in the arrays below.
    std::size_t index(int x, int y, int c) const {
        return (static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width) +
                static_cast<std::size_t>(x)) *
                   static_cast<std::size_t>(m_channels) +
               static_cast<std::size_t>(c);
    }

    // The samples in their own type; null unless the image holds that type.
    std::vector<uint8_t>* uint8Samples() { return std::get_if<std::vector<uint8_t>>(&m_samples); }
    const std::vector<uint8_t>* uint8Samples() const { return std::get_if<std::vector<uint8_t>>(&m_samples); }
    std::vector<uint16_t>* uint16Samples() { return std::get_if<std::vector<uint16_t>>(&m_samples); }
    const std::vector<uint16_t>* uint16Samples() const {
        return std::get_if<std::vector<uint16_t>>(&m_samples);
    }
    std::vector<float>* floatSamples() { return std::get_if<std::vector<float>>(&m_samples); }
    const std::vector<float>* floatSamples() const { return std::get_if<std::vector<float>>(&m_samples); }
    // The first sample's bytes, for handing all of them to a codec.
    const void* data() const;
    void* data();

    // Sample (x, y, c) as a float: integers scaled to [0, 1] (v / 255, v / 65535).
    float sample(int x, int y, int c) const;
    // Sets sample (x, y, c) from a float: integers take round(clamp(value, 0, 1) x max)
    // (NaN gives 0); floats are stored as given.
    void setSample(int x, int y, int c, float value);

    // A copy in another sample type, through sample()/setSample(); same colour space.
    std::optional<Image> converted(PixelType type, std::string& error) const;

    // Same size, channels, type, colour space and sample bits.
    friend bool operator==(const Image& a, const Image& b);

  private:
    using Samples = std::variant<std::vector<uint8_t>, std::vector<uint16_t>, std::vector<float>>;

    int m_width = 0;
    int m_height = 0;
    int m_channels = 0;
    ColorSpace m_colorSpace = ColorSpace::Linear;
    Samples m_samples;
};

} // namespace cumadh
