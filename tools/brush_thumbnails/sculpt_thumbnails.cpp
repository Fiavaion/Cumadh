#include "sculpt_thumbnails.h"

#include "core/mesh/normals.h"
#include "core/multires/multires_mesh.h"
#include "io/image/image_io.h"
#include "sculpt/alpha_image.h"
#include "sculpt/alpha_library.h"
#include "sculpt/ops/brush_op.h"
#include "sculpt/stroke_engine.h"
#include "sculpt/stroke_worker.h"
#include "thumbnail_render.h"
#include "thumbnail_strokes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace cumadh::thumbnails {

namespace {

using sculpt::BrushKind;

// The patch: a 2 x 2 plane of kBaseQuads^2 quads, subdivided twice (MUDBOX_PARITY §7 levels)
// to 192 x 192 quads, about 4 viewport pixels each: fine enough for the Knife's crease.
constexpr uint32_t kBaseQuads = 48;
constexpr uint32_t kLevels = 2;

// What the patch holds before the stroke. Brushes that reshape existing form (Smooth,
// Flatten, Scrape, Fill, Smear, Bulge, Amplify, Contrast, Pinch) need something to act on.
enum class Relief {
    Flat,       // only the gentle dome every patch has
    Bumps,      // an egg-crate of round lumps
    FaintBumps, // the same, low: detail for Contrast to exaggerate
    Lumps,      // raised lumps on flat ground, for Scrape to shave off (it leaves hollows alone)
    Pits,       // dimples in flat ground, for Fill to fill (it leaves high points alone)
    Grain,      // fine irregular grain, a few quads across: what Smooth visibly relaxes in one stroke
    FaintGrain, // the same, low: detail for Amplify (which works on the difference from smoothed)
    Ridges,     // parallel ridges along Z (upright on screen), for Pinch to draw together
};

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

// Three crossing waves of near periods: an irregular, noise-like grain without a generator.
float grain(float x, float z) {
    return std::sin(kTwoPi * (0.80f * x + 0.60f * z) / 0.100f) +
           std::sin(kTwoPi * (-0.50f * x + 0.87f * z) / 0.118f) +
           std::sin(kTwoPi * (0.20f * x - 0.98f * z) / 0.088f);
}

// Round lumps in every other cell of a 0.30 grid, 0 between them and 1 at their tops.
float lump(float x, float z) {
    return std::max(0.0f, std::sin(kTwoPi * x / 0.30f) * std::sin(kTwoPi * z / 0.30f));
}

float reliefHeight(Relief relief, float x, float z) {
    // The dome: a slight rise towards the middle, so the light varies across the tile.
    const float dome = 0.05f * (1.0f - 0.5f * (x * x + z * z));
    switch (relief) {
    case Relief::Flat: return dome;
    case Relief::Bumps: return dome + 0.026f * std::sin(kTwoPi * x / 0.26f) * std::sin(kTwoPi * z / 0.26f);
    case Relief::FaintBumps:
        return dome + 0.010f * std::sin(kTwoPi * x / 0.20f) * std::sin(kTwoPi * z / 0.20f);
    case Relief::Lumps: return dome + 0.032f * lump(x, z);
    case Relief::Pits: return dome - 0.032f * lump(x, z);
    case Relief::Grain: return dome + 0.0080f * grain(x, z);
    case Relief::FaintGrain: return dome + 0.0018f * grain(x, z);
    case Relief::Ridges: return dome + 0.014f * std::cos(kTwoPi * x / 0.18f);
    }
    return dome;
}

MultiresMesh makeFlatPatch(std::string& error) {
    Mesh base;
    const uint32_t n = kBaseQuads;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            base.positions.push_back({-1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(n), 0.0f,
                                      -1.0f + 2.0f * static_cast<float>(j) / static_cast<float>(n)});
        }
    }
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t a = j * (n + 1) + i;
            // Counter-clockwise seen from +Y: the faces look up.
            base.addFace({a, a + (n + 1), a + (n + 1) + 1, a + 1});
        }
    }
    base.rebuildAdjacency();
    MultiresMesh mesh(std::move(base));
    for (uint32_t k = 0; k < kLevels; ++k) {
        if (mesh.addLevel().status != AddLevelStatus::Added) {
            error = "the patch could not be subdivided";
        }
    }
    return mesh;
}

// The relief, written through MultiresMesh::setPositions (the one write path, CLAUDE.md).
bool shapePatch(MultiresMesh& mesh, Relief relief) {
    const std::size_t level = mesh.activeLevel();
    const Mesh& active = mesh.active();
    std::vector<uint32_t> vertices(active.vertexCount());
    std::vector<Vec3> positions(active.vertexCount());
    for (uint32_t v = 0; v < active.vertexCount(); ++v) {
        const Vec3 p = active.positions[v];
        vertices[v] = v;
        positions[v] = {p.x, reliefHeight(relief, p.x, p.z), p.z};
    }
    return mesh.setPositions(level, vertices, positions) && mesh.prepareLevel(level);
}

// The default stamp library's image called `name` (MUDBOX_PARITY §5), decoded from its PNG.
std::shared_ptr<const sculpt::AlphaImage> loadStamp(const std::filesystem::path& assets,
                                                    const std::string& name, std::string& error) {
    const std::optional<sculpt::AlphaLibrary> library =
        sculpt::loadAlphaFolder(assets / "stamps", sculpt::AlphaKind::Stamp, error);
    const sculpt::AlphaEntry* entry = library ? library->find(name) : nullptr;
    if (entry == nullptr) {
        error = "no stamp called \"" + name + "\" in " + (assets / "stamps").string();
        return nullptr;
    }
    const io::ImageReadResult read = io::readImage(entry->file);
    if (!read.ok() || read.image.uint8Samples() == nullptr) {
        error = read.ok() ? entry->file.string() + " is not an 8-bit image" : read.error;
        return nullptr;
    }
    // The first channel of each pixel (the stamps are grey).
    const Image& image = read.image;
    std::vector<uint8_t> grey(static_cast<std::size_t>(image.width()) *
                              static_cast<std::size_t>(image.height()));
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            grey[static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width()) +
                 static_cast<std::size_t>(x)] = (*image.uint8Samples())[image.index(x, y, 0)];
        }
    }
    std::optional<sculpt::AlphaImage> alpha =
        sculpt::AlphaImage::fromBytes(image.width(), image.height(), grey, error);
    return alpha ? std::make_shared<const sculpt::AlphaImage>(std::move(*alpha)) : nullptr;
}

// How one brush's thumbnail is made: the patch's relief, the stroke, and the Size (viewport
// pixels) and Strength that make the effect read at 48 px. The rest is the brush's default
// preset (defaultBrushPreset), stamp included.
struct Recipe {
    Relief relief = Relief::Flat;
    std::vector<input::PointerSample> samples;
    float size = 40.0f;
    float strength = 50.0f;
    // The level the stroke is drawn on. The umbrella-Laplacian brushes (Smooth, Amplify)
    // change a surface less per stroke the denser it is (smooth_op.h), so they work one
    // level down, as a sculptor steps down to smooth broad forms.
    std::size_t level = kLevels;
};

Recipe recipeFor(BrushKind kind) {
    const auto stroke = [](Relief relief, std::vector<input::PointerSample> samples, float size,
                           float strength, std::size_t level = kLevels) {
        return Recipe{relief, std::move(samples), size, strength, level};
    };
    // Strengths stay below 100 for the brushes that raise along the dab's average normal
    // (Sculpt, Foamy, Bulge): at full strength each dab tilts the next one's normal and the
    // stroke beads into lumps.
    switch (kind) {
    case BrushKind::Sculpt: return stroke(Relief::Flat, sCurveStroke(), 38.0f, 60.0f);
    case BrushKind::Smooth: return stroke(Relief::Grain, sCurveStroke(), 76.0f, 100.0f, 1);
    case BrushKind::Grab:
        // One drag upwards from the middle: the latched surface follows the cursor.
        return stroke(Relief::Flat, pathStroke({0.50f, 0.68f}, {0.52f, 0.42f}, 0.0f, false), 120.0f, 100.0f);
    case BrushKind::Pinch:
        // Down the middle, along the ridges: the ridges either side are drawn in to the line.
        return stroke(Relief::Ridges, pathStroke({0.50f, 0.04f}, {0.50f, 0.96f}, 0.0f, true), 100.0f, 100.0f);
    case BrushKind::Flatten: return stroke(Relief::Bumps, sCurveStroke(), 84.0f, 100.0f);
    case BrushKind::Foamy: return stroke(Relief::Flat, sCurveStroke(), 44.0f, 60.0f);
    case BrushKind::Spray: return stroke(Relief::Flat, sCurveStroke(), 64.0f, 100.0f);
    case BrushKind::Repeat: return stroke(Relief::Flat, sCurveStroke(), 34.0f, 100.0f);
    case BrushKind::Imprint: return stroke(Relief::Flat, clickStroke({0.5f, 0.5f}), 150.0f, 100.0f);
    case BrushKind::Wax: return stroke(Relief::Flat, sCurveStroke(), 40.0f, 100.0f);
    case BrushKind::Scrape: return stroke(Relief::Lumps, sCurveStroke(), 84.0f, 100.0f);
    case BrushKind::Fill: return stroke(Relief::Pits, sCurveStroke(), 84.0f, 100.0f);
    case BrushKind::Knife: return stroke(Relief::Flat, sCurveStroke(), 20.0f, 100.0f);
    case BrushKind::Smear:
        // One drag sideways: the latched lumps slide along the surface after the cursor.
        return stroke(Relief::Bumps, pathStroke({0.36f, 0.52f}, {0.62f, 0.48f}, 0.0f, false), 110.0f, 100.0f);
    case BrushKind::Bulge: return stroke(Relief::Bumps, sCurveStroke(), 50.0f, 70.0f);
    case BrushKind::Amplify: return stroke(Relief::FaintGrain, sCurveStroke(), 64.0f, 100.0f, 1);
    case BrushKind::Contrast: return stroke(Relief::FaintBumps, sCurveStroke(), 50.0f, 100.0f);
    case BrushKind::Freeze: return stroke(Relief::Flat, sCurveStroke(), 36.0f, 100.0f);
    }
    return stroke(Relief::Flat, sCurveStroke(), 36.0f, 45.0f);
}

// Runs one stroke as the app does: through a StrokeWorker (stroke_worker.h), which drives a
// StrokeEngine, or a FreezeStroke for the Freeze brush, sample by sample. Headless: no patch
// sink, no mesh lock.
bool runStroke(const std::shared_ptr<MultiresMesh>& mesh, const sculpt::StrokeSettings& settings,
               const std::vector<input::PointerSample>& samples, std::string& error) {
    bool changed = false;
    std::string failure;
    {
        sculpt::StrokeWorker worker(nullptr, [&](sculpt::StrokeOutcome& outcome) {
            changed = outcome.started && outcome.delta != nullptr;
            failure = outcome.failure.describe();
        });
        worker.beginStroke(mesh, 0, settings, thumbnailCamera(), nullptr);
        for (const input::PointerSample& sample : samples) {
            worker.addSample({sample, thumbnailViewport(), 0});
        }
        worker.endStroke(settings.preset.name);
        worker.waitUntilIdle();
    }
    if (!changed) {
        error = "the " + settings.preset.name + " stroke changed nothing" +
                (failure.empty() ? "" : ": " + failure);
    }
    return changed;
}

} // namespace

bool renderSculptThumbnails(const std::filesystem::path& assets, std::vector<Thumbnail>& out,
                            std::string& error) {
    const MultiresMesh flat = makeFlatPatch(error);
    if (!error.empty()) {
        return false;
    }
    for (std::size_t k = 0; k < sculpt::kBrushKindCount; ++k) {
        const auto kind = static_cast<BrushKind>(k);
        Recipe recipe = recipeFor(kind);
        auto mesh = std::make_shared<MultiresMesh>(flat);
        if (!mesh->setActiveLevel(recipe.level) || !shapePatch(*mesh, recipe.relief)) {
            error = "the patch could not be shaped";
            return false;
        }
        sculpt::StrokeSettings settings;
        settings.brush = kind;
        settings.preset = sculpt::defaultBrushPreset(kind);
        settings.preset.size = recipe.size;
        settings.preset.strength = recipe.strength;
        if (settings.preset.stamp.enabled) {
            settings.stampImage = loadStamp(assets, settings.preset.stamp.image, error);
            if (settings.stampImage == nullptr) {
                return false;
            }
        }
        if (!runStroke(mesh, settings, recipe.samples, error)) {
            return false;
        }
        const Mesh& level = mesh->active();
        const std::vector<Vec3> normals = computeVertexNormals(level);
        SurfaceView view{level, normals};
        if (kind == BrushKind::Freeze) {
            view.freeze = level.freeze;
        }
        out.push_back({std::string(sculpt::brushId(kind)), renderThumbnail(thumbnailCamera(), view)});
    }
    return true;
}

} // namespace cumadh::thumbnails
