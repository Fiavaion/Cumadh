#include "render/ibl.h"

#include "core/image/image.h"
#include "core/math/parallel_for.h"
#include "render/half.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cumadh::render {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

float srgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

// An orthonormal frame around a unit normal: tangent, bitangent.
void frameAround(Vec3 n, Vec3& t, Vec3& b) {
    const Vec3 up = std::abs(n.z) < 0.999f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
    t = normalize(cross(up, n));
    b = cross(n, t);
}

// A GGX-distributed half vector around `n` (alpha = roughness^2) for the point xi.
Vec3 importanceSampleGgx(Vec2 xi, Vec3 n, float alpha) {
    const float phi = 2.0f * kPi * xi.x;
    const float cosTheta = std::sqrt((1.0f - xi.y) / (1.0f + (alpha * alpha - 1.0f) * xi.y));
    const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
    Vec3 t;
    Vec3 b;
    frameAround(n, t, b);
    return normalize(t * (sinTheta * std::cos(phi)) + b * (sinTheta * std::sin(phi)) + n * cosTheta);
}

float ggxDistribution(float nDotH, float alpha) {
    const float a2 = alpha * alpha;
    const float d = nDotH * nDotH * (a2 - 1.0f) + 1.0f;
    return a2 / (kPi * d * d);
}

// Smith-GGX height-correlated visibility, G / (4 N.L N.V) (Heitz 2014), as the shader.
float smithVisibility(float nDotV, float nDotL, float alpha) {
    const float a2 = alpha * alpha;
    const float v = nDotL * std::sqrt(nDotV * nDotV * (1.0f - a2) + a2);
    const float l = nDotV * std::sqrt(nDotL * nDotL * (1.0f - a2) + a2);
    const float sum = v + l;
    return sum > 0.0f ? 0.5f / sum : 0.0f;
}

// Halves an equirect image with a 2 x 2 box (odd sizes repeat the last row or column).
EquirectImage halve(const EquirectImage& image) {
    EquirectImage half;
    half.width = std::max(1, image.width / 2);
    half.height = std::max(1, image.height / 2);
    half.texels.resize(static_cast<std::size_t>(half.width) * half.height);
    for (int y = 0; y < half.height; ++y) {
        const int y0 = std::min(2 * y, image.height - 1);
        const int y1 = std::min(2 * y + 1, image.height - 1);
        for (int x = 0; x < half.width; ++x) {
            const int x0 = std::min(2 * x, image.width - 1);
            const int x1 = std::min(2 * x + 1, image.width - 1);
            half.texels[static_cast<std::size_t>(y) * half.width + x] =
                (image.at(x0, y0) + image.at(x1, y0) + image.at(x0, y1) + image.at(x1, y1)) * 0.25f;
        }
    }
    return half;
}

// `image` at exactly width x width / 2: box-halved while at least twice as wide, then
// bilinear (texel centres to texel centres).
EquirectImage resample(const EquirectImage& image, int width) {
    EquirectImage source = image;
    while (source.width >= 2 * width) {
        source = halve(source);
    }
    if (source.width == width && source.height == width / 2) {
        return source;
    }
    EquirectImage result;
    result.width = width;
    result.height = std::max(1, width / 2);
    result.texels.resize(static_cast<std::size_t>(result.width) * result.height);
    for (int y = 0; y < result.height; ++y) {
        for (int x = 0; x < result.width; ++x) {
            result.texels[static_cast<std::size_t>(y) * result.width + x] =
                sampleEquirect(source, (x + 0.5f) / result.width, (y + 0.5f) / result.height);
        }
    }
    return result;
}

// Trilinear lookup in a mip chain.
Vec3 sampleMips(const std::vector<EquirectImage>& mips, float u, float v, float lod) {
    const float clamped = std::clamp(lod, 0.0f, static_cast<float>(mips.size() - 1));
    const int lower = static_cast<int>(std::floor(clamped));
    const int upper = std::min(lower + 1, static_cast<int>(mips.size()) - 1);
    const float t = clamped - static_cast<float>(lower);
    const Vec3 a = sampleEquirect(mips[static_cast<std::size_t>(lower)], u, v);
    if (t == 0.0f || upper == lower) {
        return a;
    }
    return a * (1.0f - t) + sampleEquirect(mips[static_cast<std::size_t>(upper)], u, v) * t;
}

void appendHalfRgba(std::vector<uint16_t>& out, Vec3 c) {
    out.push_back(floatToHalf(c.x));
    out.push_back(floatToHalf(c.y));
    out.push_back(floatToHalf(c.z));
    out.push_back(floatToHalf(1.0f));
}

} // namespace

EquirectImage constantEnvironment(int width, int height, Vec3 value) {
    EquirectImage image;
    image.width = width;
    image.height = height;
    image.texels.assign(static_cast<std::size_t>(width) * height, value);
    return image;
}

std::unique_ptr<EquirectImage> equirectFromImage(const Image& image, int maxWidth, std::string& error) {
    if (image.empty()) {
        error = "the environment image is empty";
        return nullptr;
    }
    const double aspect = static_cast<double>(image.width()) / image.height();
    if (aspect < 1.9 || aspect > 2.1) {
        error = "an environment must be an equirectangular panorama, twice as wide as it is high (this image "
                "is " +
                std::to_string(image.width()) + " x " + std::to_string(image.height()) + ")";
        return nullptr;
    }
    auto result = std::make_unique<EquirectImage>();
    result->width = image.width();
    result->height = image.height();
    result->texels.resize(static_cast<std::size_t>(image.width()) * image.height());
    const bool srgb = image.colorSpace() == ColorSpace::Srgb;
    const int channels = image.channels();
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            float rgb[3] = {};
            for (int c = 0; c < 3; ++c) {
                const int source = channels >= 3 ? c : 0; // grey (and grey + alpha) to RGB
                float value = image.sample(x, y, source);
                value = std::isfinite(value) ? std::max(0.0f, value) : 0.0f;
                rgb[c] = srgb ? srgbToLinear(value) : value;
            }
            result->texels[static_cast<std::size_t>(y) * image.width() + x] = {rgb[0], rgb[1], rgb[2]};
        }
    }
    while (result->width > maxWidth) {
        *result = halve(*result);
    }
    return result;
}

Vec3 directionOfEquirect(float u, float v) {
    const float phi = (u - 0.5f) * 2.0f * kPi;
    const float theta = v * kPi;
    return {std::sin(theta) * std::sin(phi), std::cos(theta), -std::sin(theta) * std::cos(phi)};
}

void equirectOfDirection(Vec3 direction, float& u, float& v) {
    u = 0.5f + std::atan2(direction.x, -direction.z) / (2.0f * kPi);
    v = std::acos(std::clamp(direction.y, -1.0f, 1.0f)) / kPi;
}

Vec3 sampleEquirect(const EquirectImage& image, float u, float v) {
    const float x = u * image.width - 0.5f;
    const float y = std::clamp(v * image.height - 0.5f, 0.0f, static_cast<float>(image.height - 1));
    const int x0 = static_cast<int>(std::floor(x));
    const int y0 = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);
    const auto wrap = [&image](int column) { return ((column % image.width) + image.width) % image.width; };
    const int y1 = std::min(y0 + 1, image.height - 1);
    const Vec3 top = image.at(wrap(x0), y0) * (1.0f - fx) + image.at(wrap(x0 + 1), y0) * fx;
    const Vec3 bottom = image.at(wrap(x0), y1) * (1.0f - fx) + image.at(wrap(x0 + 1), y1) * fx;
    return top * (1.0f - fy) + bottom * fy;
}

std::array<float, 9> shBasis(Vec3 d) {
    return {0.282095f,
            0.488603f * d.y,
            0.488603f * d.z,
            0.488603f * d.x,
            1.092548f * d.x * d.y,
            1.092548f * d.y * d.z,
            0.315392f * (3.0f * d.z * d.z - 1.0f),
            1.092548f * d.x * d.z,
            0.546274f * (d.x * d.x - d.y * d.y)};
}

ShCoefficients projectRadiance(const EquirectImage& image) {
    // In double: millions of small terms.
    std::array<double, 27> sums{};
    const double columnAngle = 2.0 * std::numbers::pi / image.width;
    for (int y = 0; y < image.height; ++y) {
        const double theta0 = std::numbers::pi * y / image.height;
        const double theta1 = std::numbers::pi * (y + 1) / image.height;
        const double solidAngle = columnAngle * (std::cos(theta0) - std::cos(theta1)); // exact per texel
        for (int x = 0; x < image.width; ++x) {
            const Vec3 d = directionOfEquirect((x + 0.5f) / image.width, (y + 0.5f) / image.height);
            const std::array<float, 9> basis = shBasis(d);
            const Vec3 radiance = image.at(x, y);
            for (int i = 0; i < 9; ++i) {
                const double w = basis[static_cast<std::size_t>(i)] * solidAngle;
                sums[static_cast<std::size_t>(3 * i)] += radiance.x * w;
                sums[static_cast<std::size_t>(3 * i + 1)] += radiance.y * w;
                sums[static_cast<std::size_t>(3 * i + 2)] += radiance.z * w;
            }
        }
    }
    ShCoefficients result{};
    for (std::size_t i = 0; i < 9; ++i) {
        result[i] = {static_cast<float>(sums[3 * i]), static_cast<float>(sums[3 * i + 1]),
                     static_cast<float>(sums[3 * i + 2])};
    }
    return result;
}

ShCoefficients irradianceCoefficients(const ShCoefficients& radiance) {
    constexpr float kBand[9] = {1.0f,  2.0f / 3.0f, 2.0f / 3.0f, 2.0f / 3.0f, 0.25f,
                                0.25f, 0.25f,       0.25f,       0.25f};
    ShCoefficients result{};
    for (std::size_t i = 0; i < 9; ++i) {
        result[i] = radiance[i] * kBand[i];
    }
    return result;
}

Vec3 evaluateSh(const ShCoefficients& coefficients, Vec3 direction) {
    const std::array<float, 9> basis = shBasis(direction);
    Vec3 sum;
    for (std::size_t i = 0; i < 9; ++i) {
        sum += coefficients[i] * basis[i];
    }
    return sum;
}

std::vector<EquirectImage> equirectMips(const EquirectImage& image) {
    std::vector<EquirectImage> mips{image};
    while (mips.back().width > 1 || mips.back().height > 1) {
        mips.push_back(halve(mips.back()));
    }
    return mips;
}

Vec3 prefilterGgx(const std::vector<EquirectImage>& sourceMips, Vec3 n, float roughness, int samples) {
    const float alpha = std::max(roughness * roughness, 1e-4f);
    const EquirectImage& top = sourceMips.front();
    const float texelSolidAngle =
        4.0f * kPi / (static_cast<float>(top.width) * static_cast<float>(top.height));
    Vec3 sum;
    float weight = 0.0f;
    for (int s = 0; s < samples; ++s) {
        const Vec3 h = importanceSampleGgx(
            hammersley(static_cast<uint32_t>(s), static_cast<uint32_t>(samples)), n, alpha);
        const float nDotH = std::max(dot(n, h), 0.0f);
        const Vec3 l = h * (2.0f * nDotH) - n; // V = N
        const float nDotL = dot(n, l);
        if (nDotL <= 0.0f) {
            continue;
        }
        // pdf of l = D(h) (N.H) / (4 V.H), and V.H = N.H here.
        const float pdf = ggxDistribution(nDotH, alpha) / 4.0f;
        const float sampleSolidAngle = 1.0f / (static_cast<float>(samples) * pdf + 1e-6f);
        const float lod = std::max(0.0f, 0.5f * std::log2(sampleSolidAngle / texelSolidAngle) + 1.0f);
        float u = 0.0f;
        float v = 0.0f;
        equirectOfDirection(l, u, v);
        sum += sampleMips(sourceMips, u, v, lod) * nDotL;
        weight += nDotL;
    }
    return weight > 0.0f ? sum / weight : Vec3{};
}

std::shared_ptr<EnvironmentMaps> prepareEnvironment(const EquirectImage& source, int baseWidth, int samples) {
    auto maps = std::make_shared<EnvironmentMaps>();
    maps->irradiance = irradianceCoefficients(projectRadiance(source));
    const EquirectImage base = resample(source, baseWidth);
    maps->width = base.width;
    maps->height = base.height;
    // Prefilter from the base's mip chain: its texels are what level 0 shows.
    const std::vector<EquirectImage> mips = equirectMips(base);
    maps->specularLevels.resize(kSpecularLevels);
    for (int level = 0; level < kSpecularLevels; ++level) {
        const int width = std::max(1, base.width >> level);
        const int height = std::max(1, base.height >> level);
        const float roughness = specularLevelRoughness(level);
        std::vector<Vec3> texels(static_cast<std::size_t>(width) * height);
        if (level == 0) {
            texels = base.texels; // the mirror: roughness 0
        } else {
            parallelFor(static_cast<std::size_t>(height), 4, [&](std::size_t begin, std::size_t end) {
                for (std::size_t y = begin; y < end; ++y) {
                    for (int x = 0; x < width; ++x) {
                        const Vec3 n =
                            directionOfEquirect((x + 0.5f) / width, (static_cast<float>(y) + 0.5f) / height);
                        texels[y * static_cast<std::size_t>(width) + x] =
                            prefilterGgx(mips, n, roughness, samples);
                    }
                }
            });
        }
        std::vector<uint16_t>& out = maps->specularLevels[static_cast<std::size_t>(level)];
        out.reserve(texels.size() * 4);
        for (const Vec3& c : texels) {
            appendHalfRgba(out, c);
        }
    }
    return maps;
}

Vec2 hammersley(uint32_t i, uint32_t n) {
    uint32_t bits = i;
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return {static_cast<float>(i) / static_cast<float>(n),
            static_cast<float>(bits) * 2.3283064365386963e-10f};
}

Vec2 integrateBrdf(float nDotV, float roughness, int samples) {
    const float alpha = std::max(roughness * roughness, 1e-4f);
    const float clampedNdotV = std::clamp(nDotV, 1e-4f, 1.0f);
    const Vec3 view{std::sqrt(1.0f - clampedNdotV * clampedNdotV), 0.0f, clampedNdotV};
    const Vec3 n{0.0f, 0.0f, 1.0f};
    float a = 0.0f;
    float b = 0.0f;
    for (int s = 0; s < samples; ++s) {
        const Vec3 h = importanceSampleGgx(
            hammersley(static_cast<uint32_t>(s), static_cast<uint32_t>(samples)), n, alpha);
        const float vDotH = dot(view, h);
        const Vec3 l = h * (2.0f * vDotH) - view;
        const float nDotL = l.z;
        const float nDotH = h.z;
        if (nDotL <= 0.0f || vDotH <= 0.0f) {
            continue;
        }
        // f N.L / pdf with pdf = D N.H / (4 V.H): the D cancels.
        const float visibility = smithVisibility(clampedNdotV, nDotL, alpha);
        const float weight = visibility * 4.0f * nDotL * vDotH / nDotH;
        const float fresnel = std::pow(1.0f - vDotH, 5.0f);
        a += (1.0f - fresnel) * weight;
        b += fresnel * weight;
    }
    return {a / static_cast<float>(samples), b / static_cast<float>(samples)};
}

std::vector<uint16_t> brdfLut(int size, int samples) {
    std::vector<uint16_t> texels(static_cast<std::size_t>(size) * size * 2);
    parallelFor(static_cast<std::size_t>(size), 4, [&](std::size_t begin, std::size_t end) {
        for (std::size_t row = begin; row < end; ++row) {
            const float roughness = (static_cast<float>(row) + 0.5f) / size;
            for (int column = 0; column < size; ++column) {
                const Vec2 ab = integrateBrdf((column + 0.5f) / size, roughness, samples);
                const std::size_t i = (row * static_cast<std::size_t>(size) + column) * 2;
                texels[i] = floatToHalf(ab.x);
                texels[i + 1] = floatToHalf(ab.y);
            }
        }
    });
    return texels;
}

} // namespace cumadh::render
