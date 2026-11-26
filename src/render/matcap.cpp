#include "render/matcap.h"

#include "core/math/vec.h"

#include <algorithm>
#include <cmath>

namespace cumadh::render {
namespace {

// Linear light -> 8-bit sRGB, the encoding the image is stored in.
uint8_t encodeSrgb(float linear) {
    const float c = std::clamp(linear, 0.0f, 1.0f);
    const float encoded = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::lround(encoded * 255.0f));
}

// The lit colour of a sphere point with view-space unit normal `n` (the viewer looks
// along -Z, so n = (0, 0, 1) faces the camera). All terms are in linear light.
Vec3 shade(Vec3 n) {
    const Vec3 albedo{0.52f, 0.47f, 0.42f};
    const Vec3 keyLight = normalize(Vec3{-0.45f, 0.6f, 0.66f});
    const Vec3 fillLight = normalize(Vec3{0.8f, -0.15f, 0.55f});
    const Vec3 toViewer{0.0f, 0.0f, 1.0f};

    // "Wrapped" diffuse lets the key light reach a little past the terminator, which
    // reads as soft clay rather than hard plastic.
    const float key = std::max((dot(n, keyLight) + 0.35f) / 1.35f, 0.0f);
    const float fill = std::max(dot(n, fillLight), 0.0f);
    const float sky = 0.5f + 0.5f * n.y; // brighter from above
    const float diffuse = 0.95f * key + 0.22f * fill + 0.16f * sky;

    const Vec3 halfway = normalize(keyLight + toViewer);
    const float specular = 0.18f * std::pow(std::max(dot(n, halfway), 0.0f), 24.0f);
    const float rim = 0.10f * std::pow(1.0f - std::max(n.z, 0.0f), 3.0f);

    return albedo * diffuse + Vec3{specular, specular, specular} + Vec3{rim * 0.9f, rim * 0.95f, rim};
}

} // namespace

MatcapImage generateClayMatcap(uint32_t size) {
    MatcapImage image;
    image.size = size;
    image.rgba.resize(static_cast<std::size_t>(size) * size * 4);
    for (uint32_t row = 0; row < size; ++row) {
        for (uint32_t column = 0; column < size; ++column) {
            // Texel centre -> [-1, 1]; image rows run downwards, view-space y upwards.
            float x = (static_cast<float>(column) + 0.5f) / static_cast<float>(size) * 2.0f - 1.0f;
            float y = 1.0f - (static_cast<float>(row) + 0.5f) / static_cast<float>(size) * 2.0f;
            const float r = std::sqrt(x * x + y * y);
            if (r > 1.0f) { // outside the disc: clamp to the rim
                x /= r;
                y /= r;
            }
            const float z = std::sqrt(std::max(1.0f - x * x - y * y, 0.0f));
            const Vec3 color = shade(Vec3{x, y, z});

            uint8_t* texel = &image.rgba[(static_cast<std::size_t>(row) * size + column) * 4];
            texel[0] = encodeSrgb(color.x);
            texel[1] = encodeSrgb(color.y);
            texel[2] = encodeSrgb(color.z);
            texel[3] = 255;
        }
    }
    return image;
}

} // namespace cumadh::render
