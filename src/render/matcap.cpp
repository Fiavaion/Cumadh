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

// What makes one matcap differ from another. All colours are linear light.
struct Look {
    Vec3 albedo;
    float keyWrap;    // how far the key light reaches past the terminator ("wrapped" diffuse)
    float keyWeight;  // key light, from the upper left
    float fillWeight; // fill light, from the right
    float skyWeight;  // brighter from above
    float contrast;   // > 1 deepens the shading's falloff; 1 leaves it
    float specular;   // highlight strength (white)
    float shininess;  // highlight tightness
    float rim;        // rim light strength
    Vec3 rimTint;     // multiplies the rim
    float rimFalloff; // how close to the silhouette the rim stays
};

Look lookOf(MatcapStyle style) {
    switch (style) {
    case MatcapStyle::RedWax:
        return {{0.50f, 0.045f, 0.03f}, 0.6f, 0.9f, 0.25f, 0.10f, 1.0f, 0.35f, 40.0f, 0.30f,
                {1.0f, 0.35f, 0.25f},   2.0f};
    case MatcapStyle::Porcelain:
        return {{0.78f, 0.78f, 0.76f}, 0.15f, 0.85f, 0.20f, 0.20f, 1.0f, 0.60f, 90.0f, 0.08f,
                {0.9f, 0.95f, 1.0f},   3.0f};
    case MatcapStyle::Slate:
        return {{0.07f, 0.08f, 0.10f}, 0.2f, 1.0f, 0.30f, 0.20f, 1.0f, 0.20f, 16.0f, 0.35f,
                {0.45f, 0.55f, 0.80f}, 2.5f};
    case MatcapStyle::Cavity:
        return {{0.50f, 0.50f, 0.50f}, 0.0f, 1.15f, 0.0f, 0.05f, 1.8f, 0.10f, 12.0f, 0.0f,
                {1.0f, 1.0f, 1.0f},    3.0f};
    case MatcapStyle::Clay: break;
    }
    // The original default clay: these values and the shading below give its exact bytes.
    return {{0.52f, 0.47f, 0.42f}, 0.35f, 0.95f, 0.22f, 0.16f, 1.0f, 0.18f, 24.0f, 0.10f,
            {0.9f, 0.95f, 1.0f},   3.0f};
}

// The lit colour of a sphere point with view-space unit normal `n` (the viewer looks
// along -Z, so n = (0, 0, 1) faces the camera). All terms are in linear light.
Vec3 shade(const Look& look, Vec3 n) {
    const Vec3 keyLight = normalize(Vec3{-0.45f, 0.6f, 0.66f});
    const Vec3 fillLight = normalize(Vec3{0.8f, -0.15f, 0.55f});
    const Vec3 toViewer{0.0f, 0.0f, 1.0f};

    // "Wrapped" diffuse lets the key light reach a little past the terminator, which
    // reads as soft clay or wax rather than hard plastic.
    const float key = std::max((dot(n, keyLight) + look.keyWrap) / (1.0f + look.keyWrap), 0.0f);
    const float fill = std::max(dot(n, fillLight), 0.0f);
    const float sky = 0.5f + 0.5f * n.y; // brighter from above
    float diffuse = look.keyWeight * key + look.fillWeight * fill + look.skyWeight * sky;
    if (look.contrast != 1.0f) {
        diffuse = std::pow(diffuse, look.contrast);
    }

    const Vec3 halfway = normalize(keyLight + toViewer);
    const float specular = look.specular * std::pow(std::max(dot(n, halfway), 0.0f), look.shininess);
    const float rim = look.rim * std::pow(1.0f - std::max(n.z, 0.0f), look.rimFalloff);

    return look.albedo * diffuse + Vec3{specular, specular, specular} +
           Vec3{rim * look.rimTint.x, rim * look.rimTint.y, rim * look.rimTint.z};
}

} // namespace

const char* matcapId(MatcapStyle style) {
    switch (style) {
    case MatcapStyle::Clay: return "clay";
    case MatcapStyle::RedWax: return "redWax";
    case MatcapStyle::Porcelain: return "porcelain";
    case MatcapStyle::Slate: return "slate";
    case MatcapStyle::Cavity: return "cavity";
    }
    return "clay";
}

MatcapStyle matcapFromId(std::string_view id) {
    for (const MatcapStyle style : kMatcapStyles) {
        if (id == matcapId(style)) {
            return style;
        }
    }
    return MatcapStyle::Clay;
}

MatcapImage generateMatcap(MatcapStyle style, uint32_t size) {
    const Look look = lookOf(style);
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
            const Vec3 color = shade(look, Vec3{x, y, z});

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
