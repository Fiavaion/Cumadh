#include "bake/occlusion.h"

#include "core/math/ray.h"
#include "core/multires/tangent_frame.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace cumadh::bake {

namespace {

constexpr double kPi = 3.14159265358979323846;

uint64_t splitMix(uint64_t x) {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}

// Van der Corput radical inverse in base 2.
double radicalInverse(uint32_t bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return double(bits) * 2.3283064365386963e-10;
}

double fraction(double x) { return x - std::floor(x); }

} // namespace

uint64_t sampleSeed(uint64_t seed, uint32_t udim, uint32_t x, uint32_t y, uint32_t sample) {
    uint64_t h = splitMix(seed);
    h = splitMix(h ^ udim);
    h = splitMix(h ^ (uint64_t{x} << 32 | y));
    return splitMix(h ^ sample);
}

float occludedFraction(const SourceSurface& source, Vec3 point, Vec3 axis, Vec3 faceNormal, uint32_t rays,
                       float reach, float bias, uint64_t seed) {
    if (rays == 0 || !source.bvh) {
        return 0.0f;
    }
    const Vec3 n = normalize(axis);
    const Vec3 t = anyPerpendicular(n);
    const Vec3 b = cross(n, t);
    const Vec3 lift = dot(faceNormal, n) < 0.0f ? -faceNormal : faceNormal;
    const Vec3 origin = point + lift * bias;
    // Cranley-Patterson rotation of the Hammersley set, from the seed.
    const double shift1 = double(seed >> 11) * (1.0 / 9007199254740992.0);
    const double shift2 = double(splitMix(seed) >> 11) * (1.0 / 9007199254740992.0);
    uint32_t hits = 0;
    for (uint32_t i = 0; i < rays; ++i) {
        const double u1 = fraction((i + 0.5) / rays + shift1);
        const double u2 = fraction(radicalInverse(i) + shift2);
        const double r = std::sqrt(u1);
        const double phi = 2.0 * kPi * u2;
        const double z = std::sqrt(std::max(0.0, 1.0 - u1));
        const Vec3 direction =
            normalize(t * float(r * std::cos(phi)) + b * float(r * std::sin(phi)) + n * float(z));
        const std::optional<RayHit> hit = source.bvh->raycast(*source.mesh, Ray{origin, direction});
        if (hit && hit->distance <= reach) {
            ++hits;
        }
    }
    return float(hits) / float(rays);
}

float ambientOcclusion(const SourceSurface& source, const SourcePoint& at, uint32_t rays, float maxDistance,
                       float bias, uint64_t seed) {
    return 1.0f -
           occludedFraction(source, at.position, at.normal, at.faceNormal, rays, maxDistance, bias, seed);
}

float cavity(const SourceSurface& source, const SourcePoint& at, uint32_t rays, float reach, float bias,
             uint64_t seed) {
    const float outside =
        occludedFraction(source, at.position, at.normal, at.faceNormal, rays, reach, bias, seed);
    const float inside =
        occludedFraction(source, at.position, -at.normal, at.faceNormal, rays, reach, bias, splitMix(seed));
    return 0.5f + 0.5f * (inside - outside);
}

} // namespace cumadh::bake
