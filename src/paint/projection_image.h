#pragma once

// The colour image the Projection brush lays onto the surface (MUDBOX_PARITY §9
// "Projection (image stamp with screen-space projection)"; ADR-019): a cumadh::Image
// decoded once to linear colour and alpha, so each texel's lookup is a bilinear fetch.
//
// Decoding: sRGB-tagged samples go through the sRGB curve (8-bit codes through the
// exact table of texture_format.h); linear ones are taken as they are. One channel is
// grey, two grey + alpha, three RGB, four RGBA; without an alpha channel alpha is 1.
//
// Sampling follows AlphaImage::sampleClamped (sculpt/alpha_image.h): texel i's centre at
// (i + 0.5) / width, uv (0, 0) the top-left corner, the edge texel held up to the
// border, and nothing (alpha 0) outside [0, 1]^2 or for a NaN uv.

#include "core/image/image.h"
#include "core/math/vec.h"
#include "paint/texture_format.h"

#include <memory>
#include <vector>

namespace cumadh::paint {

class ProjectionImage {
  public:
    // Null for an empty image.
    static std::shared_ptr<const ProjectionImage> fromImage(const Image& image);

    int width() const { return m_width; }
    int height() const { return m_height; }
    const Rgba& texel(int x, int y) const {
        return m_texels[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width) +
                        static_cast<std::size_t>(x)];
    }
    Rgba sampleClamped(Vec2 uv) const;

  private:
    int m_width = 0;
    int m_height = 0;
    std::vector<Rgba> m_texels;
};

} // namespace cumadh::paint
