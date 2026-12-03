#include "thumbnail_render.h"

#include "core/image/udim.h"
#include "core/math/mat4.h"
#include "paint/texture_format.h"
#include "paint/tiled_texture.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <string>
#include <vector>

namespace cumadh::thumbnails {

namespace {

// The view: 40 degrees above the patch, the surface filling the frame. kViewHeight is the
// world height the orthographic view shows (the patch is 2 x 2, so it overfills the frame
// at this pitch and no edge of it is seen).
constexpr float kPitchDegrees = 40.0f;
constexpr float kViewHeight = 1.2f;

// A neutral clay (sRGB about 173, 156, 140) and the freeze overlay's tint, both linear.
constexpr Vec3 kClay{0.42f, 0.33f, 0.26f};
constexpr Vec3 kFrozenTint{0.20f, 0.30f, 0.52f};

// The tile: a rounded square inset half a pixel, corner radius in output pixels.
constexpr float kCornerRadius = 18.0f;

struct Sample {
    float depth = -std::numeric_limits<float>::infinity(); // reversed depth: larger is nearer
    Vec3 normal;
    float freeze = 0.0f;
    Vec2 uv;
};

Vec3 mix(Vec3 a, Vec3 b, float t) { return a + (b - a) * t; }

Vec3 multiply(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

// The paint texture at `uv`, bilinear between texel centres (tiled_texture.h: texel (x, y)
// has its centre at ((x + 0.5) / side, 1 - (y + 0.5) / side)).
paint::Rgba samplePaint(const paint::TiledTexture& texture, Vec2 uv) {
    const int side = texture.side();
    const float fx = std::clamp(uv.x, 0.0f, 1.0f) * static_cast<float>(side) - 0.5f;
    const float fy = (1.0f - std::clamp(uv.y, 0.0f, 1.0f)) * static_cast<float>(side) - 0.5f;
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    const auto at = [&](int x, int y) {
        return texture.texel(kFirstUdim, std::clamp(x, 0, side - 1), std::clamp(y, 0, side - 1));
    };
    const paint::Rgba a = at(x0, y0);
    const paint::Rgba b = at(x0 + 1, y0);
    const paint::Rgba c = at(x0, y0 + 1);
    const paint::Rgba d = at(x0 + 1, y0 + 1);
    const auto lerp2 = [&](float pa, float pb, float pc, float pd) {
        const float top = pa + (pb - pa) * tx;
        const float bottom = pc + (pd - pc) * tx;
        return top + (bottom - top) * ty;
    };
    return {lerp2(a.r, b.r, c.r, d.r), lerp2(a.g, b.g, c.g, d.g), lerp2(a.b, b.b, c.b, d.b),
            lerp2(a.a, b.a, c.a, d.a)};
}

// Key, fill and rim light on a clay-like surface (directions towards the lights, world
// space). The key comes from the upper left, low enough that relief casts a gradient
// across the patch; the fill from the right keeps the shadow side readable; the rim from
// behind picks out the far slopes of every form, which the 40-degree view otherwise flattens.
Vec3 shade(Vec3 albedo, Vec3 normal, Vec3 toViewer) {
    const Vec3 key = normalize(Vec3{-0.82f, 0.50f, 0.28f});
    const Vec3 fill = normalize(Vec3{0.80f, 0.45f, 0.40f});
    const Vec3 rim = normalize(Vec3{0.30f, 0.40f, -0.86f});
    const float keyLight = std::max(0.0f, dot(normal, key));
    const float fillLight = std::max(0.0f, dot(normal, fill));
    const float rimLight = std::max(0.0f, dot(normal, rim));
    const float ambient = 0.10f + 0.08f * std::max(0.0f, normal.y); // sky above, ground below
    const Vec3 lit = albedo * (ambient + 1.45f * keyLight) +
                     multiply(albedo, Vec3{0.80f, 0.88f, 1.0f}) * (0.22f * fillLight) +
                     Vec3{1.0f, 0.96f, 0.90f} * (0.30f * rimLight * rimLight);
    const Vec3 half = normalize(key + toViewer);
    const float specular = 0.10f * std::pow(std::max(0.0f, dot(normal, half)), 28.0f);
    return lit + Vec3{specular, specular, specular};
}

// Signed distance (output pixels) from `p` to the rounded tile: negative inside.
float tileDistance(Vec2 p) {
    const float half = static_cast<float>(kThumbnailSide) * 0.5f - 0.5f;
    const float qx = std::fabs(p.x - static_cast<float>(kThumbnailSide) * 0.5f) - (half - kCornerRadius);
    const float qy = std::fabs(p.y - static_cast<float>(kThumbnailSide) * 0.5f) - (half - kCornerRadius);
    const float outside =
        std::sqrt(std::max(qx, 0.0f) * std::max(qx, 0.0f) + std::max(qy, 0.0f) * std::max(qy, 0.0f));
    return outside + std::min(std::max(qx, qy), 0.0f) - kCornerRadius;
}

} // namespace

Camera thumbnailCamera() {
    Camera camera;
    camera.projection = ProjectionMode::Orthographic;
    camera.focus = Vec3{0.0f, 0.0f, 0.0f};
    camera.pivot = camera.focus;
    camera.yaw = 0.0f;
    camera.pitch = -kPitchDegrees * std::numbers::pi_v<float> / 180.0f;
    // The orthographic view shows the perspective view's area at the focus distance
    // (camera.h): height 2 distance tan(fov / 2).
    camera.distance = kViewHeight * 0.5f / std::tan(camera.fieldOfViewY * 0.5f);
    camera.nearClip = 0.01f;
    camera.farClip = 20.0f;
    return camera;
}

Image renderThumbnail(const Camera& camera, const SurfaceView& surface) {
    constexpr int n = kViewportSide;
    const Mesh& mesh = surface.mesh;
    const Mat4 viewProjection = camera.viewProjection(1.0f);
    const bool hasFreeze = surface.freeze.size() == mesh.positions.size();
    const bool hasPaint = surface.paint != nullptr && mesh.uvs.size() == mesh.corners.size();

    // Every vertex in pixels (x right, y down: Vulkan clip space) and reversed depth.
    std::vector<Vec3> screen(mesh.positions.size());
    for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
        const Vec3 p = mesh.positions[v];
        const Vec4 clip = viewProjection * Vec4{p.x, p.y, p.z, 1.0f};
        screen[v] = {(clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(n),
                     (clip.y / clip.w * 0.5f + 0.5f) * static_cast<float>(n), clip.z / clip.w};
    }

    // Rasterise each face as a fan of triangles, keeping the nearest surface per sample.
    std::vector<Sample> samples(static_cast<std::size_t>(n) * n);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> corners = mesh.faceVertices(f);
        const uint32_t first = mesh.faces[f].firstCorner;
        for (std::size_t k = 1; k + 1 < corners.size(); ++k) {
            const std::size_t c[3] = {0, k, k + 1};
            const Vec3 a = screen[corners[c[0]]];
            const Vec3 b = screen[corners[c[1]]];
            const Vec3 d = screen[corners[c[2]]];
            const float area = (b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x);
            if (std::fabs(area) < 1e-12f) {
                continue;
            }
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, d.x}))));
            const int x1 = std::min(n - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, d.x}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, d.y}))));
            const int y1 = std::min(n - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, d.y}))));
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    const float px = static_cast<float>(x) + 0.5f;
                    const float py = static_cast<float>(y) + 0.5f;
                    const float w0 = ((b.x - px) * (d.y - py) - (b.y - py) * (d.x - px)) / area;
                    const float w1 = ((d.x - px) * (a.y - py) - (d.y - py) * (a.x - px)) / area;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                        continue;
                    }
                    const float depth = w0 * a.z + w1 * b.z + w2 * d.z;
                    Sample& s = samples[static_cast<std::size_t>(y) * n + static_cast<std::size_t>(x)];
                    if (depth <= s.depth) {
                        continue;
                    }
                    s.depth = depth;
                    const uint32_t va = corners[c[0]];
                    const uint32_t vb = corners[c[1]];
                    const uint32_t vd = corners[c[2]];
                    s.normal = surface.normals[va] * w0 + surface.normals[vb] * w1 + surface.normals[vd] * w2;
                    if (hasFreeze) {
                        s.freeze =
                            surface.freeze[va] * w0 + surface.freeze[vb] * w1 + surface.freeze[vd] * w2;
                    }
                    if (hasPaint) {
                        s.uv = mesh.uvs[first + c[0]] * w0 + mesh.uvs[first + c[1]] * w1 +
                               mesh.uvs[first + c[2]] * w2;
                    }
                }
            }
        }
    }

    // Shade every covered sample (linear colour).
    const Vec3 toViewer = -camera.forward();
    std::vector<Vec3> colour(samples.size());
    std::vector<uint8_t> covered(samples.size(), 0);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * n + static_cast<std::size_t>(x);
            const Sample& s = samples[i];
            if (!std::isfinite(s.depth)) {
                continue;
            }
            covered[i] = 1;
            Vec3 albedo = kClay;
            if (hasPaint) {
                const paint::Rgba p = samplePaint(*surface.paint, s.uv);
                albedo = mix(albedo, Vec3{p.r, p.g, p.b}, std::clamp(p.a, 0.0f, 1.0f));
            }
            float frozen = 0.0f;
            if (hasFreeze) {
                frozen = std::clamp(s.freeze, 0.0f, 1.0f);
                // Tint plus diagonal hatching (a 24-sample period, 6 output pixels), so the
                // frozen region reads by its pattern as well as its colour.
                const bool stripe = ((x + y) / 12) % 2 == 0;
                const Vec3 overlay = stripe ? kFrozenTint * 0.55f : kFrozenTint;
                albedo = mix(albedo, overlay, 0.85f * frozen);
            }
            colour[i] = shade(albedo, normalize(s.normal), toViewer);
            if (hasFreeze && frozen > 0.0f) {
                // The mask's edge, where it crosses one half within 4 samples: a dark line,
                // so the frozen shape stands out from the unfrozen clay at any size.
                const bool inside = frozen >= 0.5f;
                bool edge = false;
                for (int dy = -4; dy <= 4 && !edge; dy += 2) {
                    for (int dx = -4; dx <= 4 && !edge; dx += 2) {
                        const int sx = std::clamp(x + dx, 0, n - 1);
                        const int sy = std::clamp(y + dy, 0, n - 1);
                        const float other =
                            samples[static_cast<std::size_t>(sy) * n + static_cast<std::size_t>(sx)].freeze;
                        edge = (other >= 0.5f) != inside;
                    }
                }
                if (edge) {
                    colour[i] = colour[i] * 0.25f;
                }
            }
        }
    }

    // Average down to the thumbnail and cut the rounded tile, encoded to 8-bit sRGB.
    std::string error;
    std::optional<Image> out =
        Image::create(kThumbnailSide, kThumbnailSide, 4, PixelType::UInt8, error, ColorSpace::Srgb);
    std::vector<uint8_t>& bytes = *out->uint8Samples();
    for (int y = 0; y < kThumbnailSide; ++y) {
        for (int x = 0; x < kThumbnailSide; ++x) {
            Vec3 sum;
            int count = 0;
            for (int sy = 0; sy < kSupersample; ++sy) {
                for (int sx = 0; sx < kSupersample; ++sx) {
                    const std::size_t i = static_cast<std::size_t>(y * kSupersample + sy) * n +
                                          static_cast<std::size_t>(x * kSupersample + sx);
                    if (covered[i] != 0) {
                        sum += colour[i];
                        ++count;
                    }
                }
            }
            const float coverage =
                static_cast<float>(count) / static_cast<float>(kSupersample * kSupersample);
            const float mask =
                std::clamp(0.5f - tileDistance({static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f}),
                           0.0f, 1.0f);
            const Vec3 c = count > 0 ? sum / static_cast<float>(count) : Vec3{};
            const std::size_t o = out->index(x, y, 0);
            bytes[o + 0] = paint::linearToSrgbCode(c.x);
            bytes[o + 1] = paint::linearToSrgbCode(c.y);
            bytes[o + 2] = paint::linearToSrgbCode(c.z);
            bytes[o + 3] = static_cast<uint8_t>(std::lround(255.0f * coverage * mask));
        }
    }
    return std::move(*out);
}

} // namespace cumadh::thumbnails
