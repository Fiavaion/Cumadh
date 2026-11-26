#pragma once

// A greyscale alpha image: what stamps and stencils are made of (MUDBOX_PARITY §5).
//
// The core never decodes image files (that needs Qt or OpenImageIO, which it may not
// link); the app layer decodes a PNG, TIFF or EXR and hands the samples over as a plain
// row-major buffer, top row first, one sample per pixel: bytes (0 black .. 255 white)
// or floats in [0, 1].
//
// Sampling is bilinear, with texel i's centre at (i + 0.5) / width, so uv (0, 0) is the
// top-left corner of the image and (1, 1) the bottom-right one. Two border rules:
//   - sampleClamped: outside [0, 1] x [0, 1] the image is 0 (black), as if it were
//     surrounded by black; between the outermost texel centres and the image edge the
//     edge texel is held (clamp to edge), so the image does not darken at its own
//     border. A NaN coordinate counts as outside.
//   - sampleTiled: uv wraps (the image repeats in both directions), and bilinear
//     filtering across the seam blends the last column with the first. A NaN or
//     infinite coordinate gives 0.
// Neither allocates; both are cheap enough to call per vertex.

#include "core/math/vec.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cumadh::sculpt {

class AlphaImage {
  public:
    // Images larger than this on either side are refused (16384^2 floats is 1 GiB).
    static constexpr int kMaxSide = 16384;

    // A 1 x 1 white image: sampling it gives 1 everywhere inside [0, 1]^2.
    AlphaImage() = default;

    // Fails (with `error`) unless 1 <= width, height <= kMaxSide and there are exactly
    // width x height samples; float samples must be finite and in [0, 1].
    static std::optional<AlphaImage> fromBytes(int width, int height, std::span<const uint8_t> samples,
                                               std::string& error);
    static std::optional<AlphaImage> fromFloats(int width, int height, std::span<const float> samples,
                                                std::string& error);

    int width() const { return m_width; }
    int height() const { return m_height; }
    // The sample at column x, row y (0-based, top row first); both must be in range.
    float texel(int x, int y) const { return m_texels[static_cast<std::size_t>(y) * m_width + x]; }

    float sampleClamped(Vec2 uv) const;
    float sampleTiled(Vec2 uv) const;

    friend bool operator==(const AlphaImage&, const AlphaImage&) = default;

  private:
    int m_width = 1;
    int m_height = 1;
    std::vector<float> m_texels = {1.0f};
};

} // namespace cumadh::sculpt
