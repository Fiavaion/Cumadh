#include "paint/projection_image.h"

#include <algorithm>
#include <cmath>

namespace cumadh::paint {
namespace {

float decode(const Image& image, int x, int y, int c, bool colour) {
    if (colour && image.colorSpace() == ColorSpace::Srgb) {
        if (const std::vector<uint8_t>* bytes = image.uint8Samples()) {
            return srgbCodeToLinear((*bytes)[image.index(x, y, c)]);
        }
        return srgbToLinear(std::clamp(image.sample(x, y, c), 0.0f, 1.0f));
    }
    return image.sample(x, y, c);
}

Rgba lerp(const Rgba& a, const Rgba& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

} // namespace

std::shared_ptr<const ProjectionImage> ProjectionImage::fromImage(const Image& image) {
    if (image.empty()) {
        return nullptr;
    }
    auto out = std::make_shared<ProjectionImage>();
    out->m_width = image.width();
    out->m_height = image.height();
    out->m_texels.resize(static_cast<std::size_t>(image.width()) * static_cast<std::size_t>(image.height()));
    const int channels = image.channels();
    const bool hasAlpha = channels == 2 || channels == 4;
    const bool rgb = channels >= 3;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            Rgba& t = out->m_texels[static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width()) +
                                    static_cast<std::size_t>(x)];
            t.r = decode(image, x, y, 0, true);
            t.g = rgb ? decode(image, x, y, 1, true) : t.r;
            t.b = rgb ? decode(image, x, y, 2, true) : t.r;
            t.a = hasAlpha ? image.sample(x, y, channels - 1) : 1.0f;
        }
    }
    return out;
}

Rgba ProjectionImage::sampleClamped(Vec2 uv) const {
    if (!(uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f)) {
        return {};
    }
    const float fx =
        std::clamp(uv.x * static_cast<float>(m_width) - 0.5f, 0.0f, static_cast<float>(m_width - 1));
    const float fy =
        std::clamp(uv.y * static_cast<float>(m_height) - 0.5f, 0.0f, static_cast<float>(m_height - 1));
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const int x1 = std::min(x0 + 1, m_width - 1);
    const int y1 = std::min(y0 + 1, m_height - 1);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    return lerp(lerp(texel(x0, y0), texel(x1, y0), tx), lerp(texel(x0, y1), texel(x1, y1), tx), ty);
}

} // namespace cumadh::paint
