#pragma once

// Image-based lighting, prepared on the CPU when an environment is loaded (MUDBOX_PARITY
// §10 "IBL from EXR"; PRD M4 "image-based lighting from EXR"; ARCHITECTURE ADR-018).
//
// The split-sum approximation (Karis, "Real Shading in Unreal Engine 4", 2013) the lit
// viewport uses needs three things, all computed here, in plain C++ (no Vulkan), so they
// are unit-tested and the same on every GPU:
//   - diffuse irradiance: the environment projected onto the nine order-2 spherical
//     harmonics and convolved with the cosine lobe (Ramamoorthi and Hanrahan, "An
//     Efficient Representation for Irradiance Environment Maps", 2001). The shader
//     evaluates nine coefficients per normal; the result is irradiance / pi, the cosine-
//     weighted mean radiance, so a constant environment of radiance c gives c, and a
//     white Lambertian surface under it shows c;
//   - specular: the environment prefiltered with the GGX lobe at increasing roughness,
//     one mip level of an equirectangular image per roughness step (level i has roughness
//     i / (levels - 1); level 0 is the mirror image), sampled at lod = roughness x
//     (levels - 1). Prefiltering importance-samples GGX with the "N = V = R" assumption
//     and reads a box-filtered mip chain of the source at the lod each sample's solid
//     angle asks for (filtered importance sampling, Krivanek and Colbert, GPU Gems 3
//     ch. 20), which keeps 128 samples per texel free of fireflies;
//   - the BRDF table: for each (N.V, roughness), the scale A and bias B with which
//     F0 x A + B gives the GGX BRDF's directional albedo (Smith-GGX height-correlated
//     visibility's split-sum form with Schlick's Fresnel), as a 2-channel texture.
//
// The CPU does this once per environment (about 0.1-0.3 s for 512 x 256 in a release
// build, on all cores) rather than a compute pass per load on the GPU: the RHI has no
// compute pipelines yet, and the results are deterministic and testable here.
//
// Directions and the equirectangular layout: +Y is up; u = 0.5 + atan2(x, -z) / 2pi, so
// the image's centre column is the -Z direction (what the default camera, looking along
// -Z, sees behind the model) and u grows towards +X; v = acos(y) / pi, row 0 at the
// zenith.

#include "core/math/vec.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cumadh {
class Image;
}

namespace cumadh::render {

// Linear RGB radiance, width = 2 x height, top row first.
struct EquirectImage {
    int width = 0;
    int height = 0;
    std::vector<Vec3> texels;

    Vec3 at(int x, int y) const { return texels[static_cast<std::size_t>(y) * width + x]; }
};

// A constant environment of radiance `value`.
EquirectImage constantEnvironment(int width, int height, Vec3 value);

// An image file's pixels as linear radiance: sRGB-tagged images are decoded, grey is
// spread to RGB, alpha dropped. Images wider than `maxWidth` are box-filtered down by
// powers of two. Nothing (with `error`) unless the image is about 2:1 (an
// equirectangular panorama; 1.9 to 2.1).
std::unique_ptr<EquirectImage> equirectFromImage(const Image& image, int maxWidth, std::string& error);

Vec3 directionOfEquirect(float u, float v); // u, v in [0, 1]
void equirectOfDirection(Vec3 direction, float& u, float& v);

// Bilinear lookup, wrapping in u and clamping in v.
Vec3 sampleEquirect(const EquirectImage& image, float u, float v);

// ---- Diffuse: spherical harmonics ---------------------------------------------------

using ShCoefficients = std::array<Vec3, 9>;

// The order-2 real SH basis at a unit direction (Y00, Y1-1, Y10, Y11, Y2-2, Y2-1, Y20,
// Y21, Y22), in Ramamoorthi and Hanrahan's normalisation.
std::array<float, 9> shBasis(Vec3 direction);

// The radiance's projection onto the basis, integrated over each texel's exact solid
// angle (so a constant image projects exactly onto Y00).
ShCoefficients projectRadiance(const EquirectImage& image);

// The coefficients whose basis sum at a normal is irradiance / pi there: band l scaled
// by A_l / pi (1, 2/3, 1/4).
ShCoefficients irradianceCoefficients(const ShCoefficients& radiance);

// sum_i coefficients[i] x shBasis(n)[i].
Vec3 evaluateSh(const ShCoefficients& coefficients, Vec3 direction);

// ---- Specular: prefiltered mip chain --------------------------------------------------

inline constexpr int kSpecularLevels = 6; // roughness 0, 0.2, ..., 1
inline constexpr int kSpecularBaseWidth = 512;
inline constexpr int kPrefilterSamples = 128;

struct EnvironmentMaps {
    int width = 0; // level 0; level i is max(1, width >> i) x max(1, height >> i)
    int height = 0;
    // Per level, RGBA half floats (alpha 1), top row first.
    std::vector<std::vector<uint16_t>> specularLevels;
    ShCoefficients irradiance{}; // irradianceCoefficients of the source
};

// The level of each roughness: roughness = level / (kSpecularLevels - 1).
inline float specularLevelRoughness(int level) { return static_cast<float>(level) / (kSpecularLevels - 1); }

// Prefilters `source` (see the top of this file). `baseWidth` is level 0's width; the
// source is box-filtered (or bilinearly enlarged) to it.
std::shared_ptr<EnvironmentMaps> prepareEnvironment(const EquirectImage& source,
                                                    int baseWidth = kSpecularBaseWidth,
                                                    int samples = kPrefilterSamples);

// One texel of the GGX prefilter of `source` for direction `n` at `roughness`, with
// `samples` importance samples (exposed for tests).
Vec3 prefilterGgx(const std::vector<EquirectImage>& sourceMips, Vec3 n, float roughness, int samples);
// The box-filtered mip chain of `image`, down to 1 x 1 rows (level 0 = image).
std::vector<EquirectImage> equirectMips(const EquirectImage& image);

// ---- The BRDF table -------------------------------------------------------------------

inline constexpr int kBrdfLutSize = 64;
inline constexpr int kBrdfLutSamples = 512;

// (A, B) for N.V = `nDotV` and perceptual `roughness` (GGX alpha = roughness^2), by
// importance-sampling GGX with `samples` Hammersley points.
Vec2 integrateBrdf(float nDotV, float roughness, int samples);

// kBrdfLutSize^2 texels of (A, B) as half floats: column i has N.V = (i + 0.5) / size,
// row j roughness = (j + 0.5) / size, row 0 first (the texture's v = roughness).
std::vector<uint16_t> brdfLut(int size = kBrdfLutSize, int samples = kBrdfLutSamples);

// The 2D Hammersley point i of n.
Vec2 hammersley(uint32_t i, uint32_t n);

} // namespace cumadh::render
