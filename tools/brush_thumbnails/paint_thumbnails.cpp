#include "paint_thumbnails.h"

#include "core/bvh/base_bvh.h"
#include "core/bvh/level_bvh.h"
#include "core/image/image.h"
#include "core/mesh/normals.h"
#include "paint/channel_stack.h"
#include "paint/paint_settings.h"
#include "paint/paint_stroke.h"
#include "paint/projection_image.h"
#include "paint/texture_format.h"
#include "paint/uv_coverage.h"
#include "sculpt/falloff_curve.h"
#include "thumbnail_render.h"
#include "thumbnail_strokes.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <utility>

namespace cumadh::thumbnails {

namespace {

using paint::PaintBrushKind;

constexpr uint32_t kQuads = 192; // as the sculpt patch's level 2
constexpr int kTextureSide = 1024;
// Every paint brush: Eraser is PaintBrushKind's last (paint_settings.h).
constexpr std::size_t kPaintBrushCount = static_cast<std::size_t>(PaintBrushKind::Eraser) + 1;

// The stroke colour every paint thumbnail shows (sRGB 38, 104, 214, a clear blue against the
// clay), and the second colour of the patterns laid down first (sRGB 240, 176, 40). Functions,
// not constants: the sRGB tables they read are built during static initialisation too.
paint::Rgba fromSrgb(uint8_t r, uint8_t g, uint8_t b) {
    return {paint::srgbCodeToLinear(r), paint::srgbCodeToLinear(g), paint::srgbCodeToLinear(b), 1.0f};
}
paint::Rgba strokeColour() { return fromSrgb(38, 104, 214); }
paint::Rgba patternColour() { return fromSrgb(240, 176, 40); }

// The paint patch: the sculpt patch's 2 x 2 plane and dome, one UV chart over UDIM 1001
// (v up = towards -Z, so the texture is upright in the view). `bumps`: the Dry Brush's patch
// also has the sculpt Smooth thumbnail's lumps, raised areas for it to find.
Mesh makePaintPatch(bool bumps) {
    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    Mesh mesh;
    const uint32_t n = kQuads;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(n);
            const float z = -1.0f + 2.0f * static_cast<float>(j) / static_cast<float>(n);
            float y = 0.05f * (1.0f - 0.5f * (x * x + z * z));
            if (bumps) {
                y += 0.026f * std::sin(kTwoPi * x / 0.26f) * std::sin(kTwoPi * z / 0.26f);
            }
            mesh.positions.push_back({x, y, z});
        }
    }
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t a = j * (n + 1) + i;
            const uint32_t corners[4] = {a, a + (n + 1), a + (n + 1) + 1, a + 1};
            mesh.addFace({corners[0], corners[1], corners[2], corners[3]});
            for (const uint32_t v : corners) {
                const Vec3 p = mesh.positions[v];
                mesh.uvs.push_back({(p.x + 1.0f) * 0.5f, (1.0f - p.z) * 0.5f});
            }
        }
    }
    mesh.rebuildAdjacency();
    return mesh;
}

// A checker of the two colours, 8 x 8 cells of 8 pixels: the Projection brush's image.
std::shared_ptr<const paint::ProjectionImage> checkerImage() {
    std::string error;
    std::optional<Image> image = Image::create(64, 64, 4, PixelType::UInt8, error, ColorSpace::Srgb);
    std::vector<uint8_t>& bytes = *image->uint8Samples();
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x) {
            const bool odd = ((x / 8) + (y / 8)) % 2 == 1;
            const uint8_t rgb[3] = {static_cast<uint8_t>(odd ? 38 : 240),
                                    static_cast<uint8_t>(odd ? 104 : 176),
                                    static_cast<uint8_t>(odd ? 214 : 40)};
            const std::size_t o = image->index(x, y, 0);
            bytes[o + 0] = rgb[0];
            bytes[o + 1] = rgb[1];
            bytes[o + 2] = rgb[2];
            bytes[o + 3] = 255;
        }
    }
    return paint::ProjectionImage::fromImage(*image);
}

// The patch and what paints on it: the stack's one layer, the BVH and the UV coverage.
struct PaintScene {
    Mesh mesh;
    std::shared_ptr<LevelBvh> bvh;
    paint::UvCoverage coverage;
    paint::ChannelStack stack;
    uint32_t layer = 0;

    explicit PaintScene(bool bumps)
        : mesh(makePaintPatch(bumps)), coverage(paint::UvCoverage::build(mesh, kTextureSide)),
          stack(paint::PaintChannel::Diffuse, kTextureSide) {
        bvh = LevelBvh::build(std::make_shared<const BaseBvh>(mesh), mesh, mesh, 0);
        layer = stack.addLayer("thumbnail");
    }
};

paint::PaintSettings settingsFor(PaintBrushKind kind, float size, float strength, paint::Rgba colour) {
    paint::PaintSettings settings;
    settings.brush = kind;
    settings.preset = paint::defaultPaintPreset(kind);
    settings.preset.size = size;
    settings.preset.strength = strength;
    settings.colour = colour;
    return settings;
}

// Runs one stroke as the app's paint stroke job does on the CPU (app/paint_stroke_job.cpp):
// deferred, each batch's dabs resolved together; here every sample is its own batch.
bool paintStroke(PaintScene& scene, const paint::PaintSettings& settings,
                 const std::vector<input::PointerSample>& samples, std::string& error) {
    paint::PaintStroke stroke(scene.stack, scene.layer, scene.mesh, *scene.bvh, scene.coverage, settings,
                              thumbnailCamera());
    stroke.setDeferred(true);
    if (!stroke.begin()) {
        error = "a paint stroke was refused";
        return false;
    }
    for (const input::PointerSample& sample : samples) {
        stroke.add(sample, thumbnailViewport());
        stroke.resolve();
    }
    if (stroke.finish(std::string(paint::paintBrushName(settings.brush))) == nullptr) {
        error = "the " + std::string(paint::paintBrushName(settings.brush)) + " stroke changed nothing";
        return false;
    }
    scene.stack.updateComposite();
    return true;
}

// The brush's thumbnail: what it needs laid down first, then its stroke.
bool paintThumbnail(PaintBrushKind kind, PaintScene& scene, std::string& error) {
    const auto brush = [&](const paint::PaintSettings& settings,
                           const std::vector<input::PointerSample>& samples) {
        return paintStroke(scene, settings, samples, error);
    };
    switch (kind) {
    case PaintBrushKind::Paint:
        return brush(settingsFor(kind, 30.0f, 100.0f, strokeColour()), sCurveStroke());
    case PaintBrushKind::Airbrush:
        // Flow builds up dab by dab: a wide, soft stroke, densest along its middle.
        return brush(settingsFor(kind, 52.0f, 12.0f, strokeColour()), sCurveStroke());
    case PaintBrushKind::DryBrush:
        // A broad stroke over lumps: colour only on their tops.
        return brush(settingsFor(kind, 84.0f, 100.0f, strokeColour()), sCurveStroke());
    case PaintBrushKind::Clone: {
        // Stripes on the left, then a stroke on the right that copies them across.
        for (int s = 0; s < 6; ++s) {
            const float y = 0.16f + 0.13f * static_cast<float>(s);
            const paint::Rgba colour = s % 2 == 0 ? strokeColour() : patternColour();
            if (!brush(settingsFor(PaintBrushKind::Paint, 28.0f, 100.0f, colour),
                       pathStroke({0.04f, y}, {0.42f, y}, 0.0f, false))) {
                return false;
            }
        }
        paint::PaintSettings clone = settingsFor(kind, 60.0f, 100.0f, strokeColour());
        clone.cloneOffset = {-0.30f, 0.0f}; // half the view to the left (the view spans 0.6 of U)
        return brush(clone, pathStroke({0.74f, 0.14f}, {0.74f, 0.86f}, 0.04f, false));
    }
    case PaintBrushKind::Projection: {
        paint::PaintSettings projection = settingsFor(kind, 44.0f, 100.0f, strokeColour());
        projection.projection = checkerImage();
        projection.projectionPlacement.centre = thumbnailViewport() * 0.5f;
        projection.projectionPlacement.scale =
            static_cast<float>(kViewportSide) / 64.0f; // the image fills the view
        return brush(projection, sCurveStroke());
    }
    case PaintBrushKind::Eraser: {
        // The patch painted over (one stroke wider than the view with the flat falloff: an
        // even coat), then the stroke takes the paint off again.
        paint::PaintSettings coat = settingsFor(PaintBrushKind::Paint, 420.0f, 100.0f, strokeColour());
        coat.preset.falloff = sculpt::findFalloffPreset("flat")->curve;
        if (!brush(coat, pathStroke({0.0f, 0.5f}, {1.0f, 0.5f}, 0.0f, false))) {
            return false;
        }
        return brush(settingsFor(kind, 40.0f, 100.0f, strokeColour()), sCurveStroke());
    }
    }
    return false;
}

} // namespace

bool renderPaintThumbnails(std::vector<Thumbnail>& out, std::string& error) {
    for (std::size_t k = 0; k < kPaintBrushCount; ++k) {
        const auto kind = static_cast<PaintBrushKind>(k);
        PaintScene scene(kind == PaintBrushKind::DryBrush);
        if (!scene.bvh) {
            error = "the paint patch has no BVH";
            return false;
        }
        if (!paintThumbnail(kind, scene, error)) {
            return false;
        }
        const std::vector<Vec3> normals = computeVertexNormals(scene.mesh);
        SurfaceView view{scene.mesh, normals};
        view.paint = &scene.stack.composite();
        out.push_back({std::string(paint::paintBrushId(kind)), renderThumbnail(thumbnailCamera(), view)});
    }
    return true;
}

} // namespace cumadh::thumbnails
