// The cases of `cumadh --smoke-gpu-paint` (smoke_gpu_paint.h; ARCHITECTURE ADR-023 (c)).

#include "app/paint_textures.h"
#include "app/smoke_gpu_paint.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/bvh/base_bvh.h"
#include "core/bvh/level_bvh.h"
#include "core/image/image.h"
#include "core/mesh/mesh.h"
#include "core/scene/camera.h"
#include "paint/channel_stack.h"
#include "paint/gpu_paint_stroke.h"
#include "paint/paint_stroke.h"
#include "paint/uv_coverage.h"
#include "render/texture_data.h"
#include "sculpt/alpha_image.h"
#include "sculpt/falloff_curve.h"

#include <spdlog/spdlog.h>

#include <QCoreApplication>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cumadh::app {
namespace {

using paint::BlendMode;
using paint::PaintBrushKind;
using paint::TextureFormat;
using paint::TileKey;

constexpr int kSide = 1024;
constexpr int kUdim = kFirstUdim;
constexpr Vec2 kViewport{800.0f, 600.0f};

struct Case {
    QString name;
    PaintBrushKind brush = PaintBrushKind::Paint;
    TextureFormat format;
    BlendMode blend = BlendMode::Normal;
    bool stamp = false;
    bool stencil = false;
    bool display = false;
    bool tight = false; // the tightly packed islands' fixture
};

// ---- The scene ----------------------------------------------------------------------------

// A wavy plane over [0, 1]^2 facing +z, its quadrants four UV islands with gutters between.
struct Fixture {
    Mesh mesh;
    std::shared_ptr<const BaseBvh> base;
    std::shared_ptr<LevelBvh> bvh;
    paint::UvCoverage coverage;
    Camera camera;
};

// `tight`: 64 islands of 6 x 6 quads packed closely and shuffled in UV (below), so a dab's seam
// padding reaches texels another island covers (which it must not paint) and many gutters.
std::unique_ptr<Fixture> makeFixture(bool tight) {
    auto f = std::make_unique<Fixture>();
    constexpr uint32_t n = 48;
    Mesh& mesh = f->mesh;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = static_cast<float>(i) / static_cast<float>(n);
            const float y = static_cast<float>(j) / static_cast<float>(n);
            mesh.positions.push_back({x, y, 0.03f * std::sin(9.0f * x) * std::cos(7.0f * y)});
        }
    }
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t corners[4] = {j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1,
                                         (j + 1) * (n + 1) + i};
            mesh.addFace(corners);
            const float qx = i < n / 2 ? 0.0f : 0.5f;
            const float qy = j < n / 2 ? 0.0f : 0.5f;
            // Island (i / 6, j / 6) of the surface goes to UV cell (3 i / 6 mod 8, 5 j / 6 mod 8):
            // islands next to each other in UV are far apart on the surface, so a dab near an
            // island's border meets gutter and other islands' texels it must not reach. Gaps
            // between cells: 1 texel across, 6 texels up and down.
            const float gapX = 1.0f / static_cast<float>(kSide);
            const float gapY = 6.0f / static_cast<float>(kSide);
            const float wx = static_cast<float>(i / 6) / 8.0f;
            const float wy = static_cast<float>(j / 6) / 8.0f;
            const float cx = static_cast<float>((3 * (i / 6)) % 8) / 8.0f;
            const float cy = static_cast<float>((5 * (j / 6)) % 8) / 8.0f;
            for (const uint32_t v : corners) {
                const Vec3 p = mesh.positions[v];
                mesh.uvs.push_back(
                    tight ? Vec2{cx + 0.5f * gapX + (p.x - wx) * (1.0f - 8.0f * gapX),
                                 cy + 0.5f * gapY + (p.y - wy) * (1.0f - 8.0f * gapY)}
                          : Vec2{qx + 0.01f + (p.x - qx) * 0.96f, qy + 0.01f + (p.y - qy) * 0.96f});
            }
        }
    }
    f->base = std::make_shared<const BaseBvh>(mesh);
    f->bvh = LevelBvh::build(f->base, mesh, mesh, 0);
    f->coverage = paint::UvCoverage::build(mesh, kSide);
    f->camera.focus = {0.5f, 0.5f, 0.0f};
    f->camera.pivot = f->camera.focus;
    f->camera.distance = 1.6f;
    f->camera.yaw = 0.0f;
    f->camera.pitch = 0.0f;
    return f;
}

// The stroke: 36 samples across the plane (over island seams) and back over part of the way,
// so tiles read back while the stroke goes on are painted again; pressure rising and falling.
std::vector<input::PointerSample> strokeSamples() {
    constexpr int kSamples = 36;
    std::vector<input::PointerSample> samples;
    for (int i = 0; i < kSamples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSamples - 1);
        const float along = t < 0.65f ? t / 0.65f : 1.0f - (t - 0.65f) / 0.35f * 0.6f;
        input::PointerSample s;
        s.timeSeconds = 10.0 + 0.005 * i;
        s.position = {170.0f + 470.0f * along,
                      400.0f - 220.0f * along + 60.0f * std::sin(6.0f * along) + (t < 0.65f ? 0.0f : 25.0f)};
        s.pressure = 0.45f + 0.5f * std::sin(3.0f * t);
        s.kind = input::PointerKind::Pen;
        s.device = input::PointerDevice::Stylus;
        s.phase = i == 0 ? input::PointerPhase::Press
                         : (i == kSamples - 1 ? input::PointerPhase::Release : input::PointerPhase::Move);
        s.buttons = i == kSamples - 1 ? 0 : 1;
        samples.push_back(s);
    }
    return samples;
}

constexpr std::size_t kBatch = 3; // samples per worker batch

// A pattern painted over most of a layer before the stroke (partial alpha, so blending,
// clone sources, erasing and stroke-start copies all have something to work on).
void prefill(paint::ChannelStack& stack, uint32_t layer, float seed, int from, int to) {
    paint::TiledTexture& texels = stack.layer(layer)->texels;
    const int perSide = kSide / paint::kTileSide;
    for (int ty = from / paint::kTileSide; ty < to / paint::kTileSide; ++ty) {
        for (int tx = from / paint::kTileSide; tx < to / paint::kTileSide; ++tx) {
            paint::Tile& tile = texels.obtain({kUdim, static_cast<uint32_t>(ty * perSide + tx)});
            for (int texel = 0; texel < paint::kTileTexels; ++texel) {
                const float x = static_cast<float>(tx * paint::kTileSide + texel % paint::kTileSide);
                const float y = static_cast<float>(ty * paint::kTileSide + texel / paint::kTileSide);
                const auto fract = [](float v) { return v - std::floor(v); };
                tile.store(texel, {fract(x * 0.0131f + seed), fract(y * 0.0173f + 0.3f * seed),
                                   0.5f + 0.5f * std::sin(0.05f * x + seed),
                                   0.25f + 0.7f * fract((x + y) * 0.0021f)});
            }
        }
    }
}

struct Layers {
    uint32_t bottom = 0;
    uint32_t top = 0; // painted
};

Layers fillStack(paint::ChannelStack& stack, BlendMode blend) {
    Layers layers;
    layers.bottom = stack.addLayer("bottom");
    layers.top = stack.addLayer("top");
    stack.setBlendMode(layers.top, blend);
    stack.setOpacity(layers.top, 0.85f);
    prefill(stack, layers.bottom, 0.1f, 64, 960);
    prefill(stack, layers.top, 0.6f, 320, 704);
    return layers;
}

std::shared_ptr<const sculpt::AlphaImage> ringsImage(int side) {
    std::vector<float> texels;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) / static_cast<float>(side) - 0.5f;
            const float dy = (static_cast<float>(y) + 0.5f) / static_cast<float>(side) - 0.47f;
            texels.push_back(0.5f + 0.5f * std::cos(40.0f * std::sqrt(dx * dx + dy * dy)));
        }
    }
    std::string error;
    return std::make_shared<const sculpt::AlphaImage>(
        *sculpt::AlphaImage::fromFloats(side, side, texels, error));
}

std::shared_ptr<const paint::ProjectionImage> projectionImage() {
    std::string error;
    std::optional<Image> image = Image::create(96, 64, 4, PixelType::UInt8, error, ColorSpace::Srgb);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 96; ++x) {
            image->setSample(x, y, 0, static_cast<float>(x) / 95.0f);
            image->setSample(x, y, 1, static_cast<float>(y) / 63.0f);
            image->setSample(x, y, 2, 0.5f + 0.5f * std::sin(0.3f * static_cast<float>(x + y)));
            image->setSample(x, y, 3, x < 80 ? 1.0f : 0.4f);
        }
    }
    return paint::ProjectionImage::fromImage(*image);
}

paint::PaintSettings settingsFor(const Case& c) {
    paint::PaintSettings settings;
    settings.brush = c.brush;
    settings.preset = paint::defaultPaintPreset(c.brush);
    settings.preset.size = 70.0f;
    settings.preset.strength = c.brush == PaintBrushKind::Airbrush ? 40.0f : 80.0f;
    settings.colour = {0.9f, 0.35f, 0.1f, 1.0f};
    settings.dryDepth = 0.2f;
    settings.cloneOffset = {0.13f, -0.07f};
    if (c.brush == PaintBrushKind::Projection) {
        settings.projection = projectionImage();
        settings.projectionPlacement.centre = {400.0f, 300.0f};
        settings.projectionPlacement.scale = 6.0f;
        settings.projectionPlacement.angle = 10.0f;
    }
    if (c.stamp) {
        settings.preset.stamp.enabled = true;
        settings.preset.stamp.rotation = sculpt::StampRotation::Random;
        settings.preset.stamp.randomScale = 0.2f;
        settings.preset.stamp.fade = 0.3f;
        settings.stampImage = ringsImage(32);
    }
    if (c.stencil) {
        settings.stencil.image = ringsImage(64);
        settings.stencil.options.enabled = true;
        settings.stencil.options.opacity = 0.85f;
        settings.stencil.options.tile = true;
        settings.stencil.placement.centre = {400.0f, 300.0f};
        settings.stencil.placement.scale = 3.0f;
        settings.stencil.placement.angle = 20.0f;
    }
    return settings;
}

// ---- Comparisons --------------------------------------------------------------------------

using Snapshot = std::map<TileKey, paint::Tile>;

Snapshot snapshotOf(const paint::TiledTexture& texture) {
    Snapshot out;
    for (const TileKey& key : texture.keys()) {
        out.emplace(key, *texture.find(key));
    }
    return out;
}

bool sameAs(const paint::TiledTexture& texture, const Snapshot& snapshot) {
    for (const TileKey& key : texture.keys()) {
        const auto it = snapshot.find(key);
        if (!paint::sameContent(texture.find(key), it == snapshot.end() ? nullptr : &it->second)) {
            return false;
        }
    }
    for (const auto& [key, tile] : snapshot) {
        if (!paint::sameContent(texture.find(key), &tile)) {
            return false;
        }
    }
    return true;
}

// The first sample where `texture` and `snapshot` differ by bits, described; empty if none.
QString firstDifference(const paint::TiledTexture& texture, const Snapshot& snapshot) {
    std::vector<TileKey> keys = texture.keys();
    for (const auto& [key, tile] : snapshot) {
        keys.push_back(key);
    }
    std::sort(keys.begin(), keys.end());
    const std::size_t samples =
        static_cast<std::size_t>(paint::kTileTexels) * static_cast<std::size_t>(texture.format().channels);
    for (const TileKey& key : keys) {
        const auto it = snapshot.find(key);
        const paint::Tile* a = texture.find(key);
        const paint::Tile* b = it == snapshot.end() ? nullptr : &it->second;
        if (paint::sameContent(a, b)) {
            continue;
        }
        const auto bits = [](const paint::Tile* tile, std::size_t i) -> uint64_t {
            if (tile == nullptr) {
                return 0;
            }
            if (const auto* u8 = tile->uint8Samples()) {
                return (*u8)[i];
            }
            if (const auto* u16 = tile->uint16Samples()) {
                return (*u16)[i];
            }
            uint32_t word = 0;
            std::memcpy(&word, &(*tile->floatSamples())[i], 4);
            return word;
        };
        for (std::size_t i = 0; i < samples; ++i) {
            if (bits(a, i) != bits(b, i)) {
                return QStringLiteral("tile %1:%2 sample %3: %4 against %5 (bits; tiles %6, %7)")
                    .arg(key.udim)
                    .arg(key.index)
                    .arg(i)
                    .arg(bits(a, i), 0, 16)
                    .arg(bits(b, i), 0, 16)
                    .arg(a != nullptr ? QStringLiteral("held") : QStringLiteral("none"))
                    .arg(b != nullptr ? QStringLiteral("held") : QStringLiteral("none"));
            }
        }
    }
    return {};
}

// Raw sample `i` of a tile as a double (integer codes, or float values).
double rawSample(const paint::Tile* tile, std::size_t i) {
    if (tile == nullptr) {
        return 0.0;
    }
    if (const auto* u8 = tile->uint8Samples()) {
        return (*u8)[i];
    }
    if (const auto* u16 = tile->uint16Samples()) {
        return (*u16)[i];
    }
    return (*tile->floatSamples())[i];
}

struct Difference {
    double largest = 0.0;  // in LSB (integer) or relative units of 2^-18 (float)
    uint64_t outliers = 0; // texels beyond the tolerance
    uint64_t painted = 0;  // texels either result changed from the stroke's start
};

// GPU against CPU over every tile either holds, with `start` the state before the stroke.
Difference compare(const paint::TiledTexture& cpu, const paint::TiledTexture& gpu, const Snapshot& start,
                   const TextureFormat& format) {
    Difference d;
    std::vector<TileKey> keys = cpu.keys();
    const std::vector<TileKey> more = gpu.keys();
    keys.insert(keys.end(), more.begin(), more.end());
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    const auto channels = static_cast<std::size_t>(format.channels);
    const bool isFloat = format.type == PixelType::Float32;
    for (const TileKey& key : keys) {
        const paint::Tile* a = cpu.find(key);
        const paint::Tile* b = gpu.find(key);
        const auto s = start.find(key);
        const paint::Tile* before = s == start.end() ? nullptr : &s->second;
        for (std::size_t texel = 0; texel < static_cast<std::size_t>(paint::kTileTexels); ++texel) {
            bool changed = false;
            double worst = 0.0;
            for (std::size_t c = 0; c < channels; ++c) {
                const std::size_t i = texel * channels + c;
                const double va = rawSample(a, i);
                const double vb = rawSample(b, i);
                const double v0 = rawSample(before, i);
                changed = changed || va != v0 || vb != v0;
                const double diff = std::fabs(va - vb);
                const double units =
                    isFloat ? diff / (std::ldexp(1.0, -18) * std::max(1.0, std::fabs(va))) : diff;
                worst = std::max(worst, units);
            }
            d.painted += changed ? 1 : 0;
            d.largest = std::max(d.largest, worst);
            d.outliers += worst > 1.0 ? 1 : 0;
        }
    }
    return d;
}

QString describe(const Difference& d) {
    return QStringLiteral("max %1, outliers %2 of %3")
        .arg(d.largest, 0, 'g', 3)
        .arg(d.outliers)
        .arg(d.painted);
}

bool withinTolerance(const Difference& d) { return d.outliers * 2000 <= d.painted; }

// ---- The GPU side -------------------------------------------------------------------------

struct GpuRun {
    std::unique_ptr<paint::ChannelStack> stack;
    std::unique_ptr<PaintChannelTextures> textures;
    Layers layers;
    Snapshot layerBefore;
    Snapshot compositeBefore;
    std::unique_ptr<paint::PaintStrokeDelta> delta;
    QString failure;
};

GpuRun gpuStroke(const Case& c, const Fixture& f, VulkanViewport& viewport) {
    GpuRun run;
    run.stack = std::make_unique<paint::ChannelStack>(paint::PaintChannel::Diffuse, kSide, c.format);
    run.layers = fillStack(*run.stack, c.blend);
    const std::array<int, 1> udims{kUdim};
    run.textures = std::make_unique<PaintChannelTextures>(*run.stack, udims, MaterialChannel::Diffuse);
    run.textures->setGpu(viewport.paintJobSink(), viewport.paintBudget());
    // The composite before the stroke, made by the GPU as every GPU-mode composite is.
    run.stack->markAllDirty();
    run.textures->flush(*run.stack, nullptr, {}, 0);
    run.layerBefore = snapshotOf(run.stack->layer(run.layers.top)->texels);
    run.compositeBefore = snapshotOf(run.stack->composite());

    paint::GpuPaintStroke stroke(*run.stack, run.layers.top, f.mesh, *f.bvh, f.coverage, settingsFor(c),
                                 f.camera, *run.textures->cache());
    if (!stroke.begin()) {
        run.failure = QStringLiteral("the GPU stroke refused to begin");
        return run;
    }
    const std::vector<input::PointerSample> samples = strokeSamples();
    for (std::size_t first = 0; first < samples.size(); first += kBatch) {
        for (std::size_t i = first; i < std::min(samples.size(), first + kBatch); ++i) {
            stroke.add(samples[i], kViewport);
        }
        paint::GpuWork work;
        if (!stroke.build(work)) {
            run.failure = QStringLiteral("a batch did not fit the GPU budget");
            return run;
        }
        if (!work.empty()) {
            run.textures->post(run.textures->job(std::move(work)), 0);
        }
    }
    paint::GpuWork last;
    if (!stroke.finish(last)) {
        run.failure = QStringLiteral("the last batch did not fit the GPU budget");
        return run;
    }
    run.textures->post(run.textures->job(std::move(last)), 0);
    if (!stroke.collect(std::chrono::seconds(60))) {
        run.failure = QStringLiteral("a readback did not come back");
        return run;
    }
    run.delta = stroke.apply("gpu");
    if (!run.delta) {
        run.failure = QStringLiteral("the GPU stroke changed nothing");
    }
    // As the stroke job does: the dropped tiles shown again, then the worker's flush.
    run.textures->show(*run.stack, stroke.droppedKeys(), 0);
    run.textures->flush(*run.stack, nullptr, {}, 0);
    return run;
}

// The paint texture's GPU image against the CPU's conversion of the read-back composite.
QString checkDisplay(const GpuRun& run, VulkanViewport& viewport) {
    const paint::ChannelStack& stack = *run.stack;
    const std::shared_ptr<const render::LiveTexture> texture = run.textures->texture(kUdim);
    const std::vector<TileKey> keys = stack.composite().keys();
    if (keys.empty() || !texture) {
        return QStringLiteral("nothing to show");
    }
    const int perSide = kSide / paint::kTileSide;
    const std::array<TileKey, 3> probes{keys.front(), keys[keys.size() / 2], keys.back()};
    for (const TileKey& key : probes) {
        const int bx = static_cast<int>(key.index) % perSide;
        const int by = static_cast<int>(key.index) / perSide;
        std::vector<render::TextureRegion> regions;
        std::array<float, 4> top{};
        render::blockLevels(compositeBlock(stack, key), bx, by, true, regions, top);
        for (const render::TextureRegion& region : regions) {
            if (region.level != 0 && region.level != 3 && region.level != 6) {
                continue;
            }
            std::vector<std::byte> read;
            QString error;
            if (!viewport.readLiveTexture(texture, region.level, region.x, region.y, region.width,
                                          region.height, read, &error)) {
                return error;
            }
            if (read != region.bytes) {
                return QStringLiteral("block (%1, %2) level %3 differs from the composite's")
                    .arg(bx)
                    .arg(by)
                    .arg(region.level);
            }
        }
    }
    // The 1 x 1 top level: every block's value, as the CPU pyramid makes it.
    render::BlockPyramid pyramid(kSide, texture->format);
    for (const TileKey& key : keys) {
        std::vector<render::TextureRegion> regions;
        std::array<float, 4> top{};
        render::blockLevels(compositeBlock(stack, key), static_cast<int>(key.index) % perSide,
                            static_cast<int>(key.index) / perSide, true, regions, top);
        pyramid.setTop(static_cast<int>(key.index) % perSide, static_cast<int>(key.index) / perSide, top);
    }
    std::vector<render::TextureRegion> above;
    pyramid.takeRegions(above);
    const render::TextureRegion& last = above.back();
    std::vector<std::byte> read;
    QString error;
    if (!viewport.readLiveTexture(texture, last.level, 0, 0, 1, 1, read, &error)) {
        return error;
    }
    if (read != last.bytes) {
        return QStringLiteral("the top mip level differs from the composite's");
    }
    return {};
}

GpuPaintCaseResult runCase(const Case& c, const Fixture& f, VulkanViewport& viewport) {
    GpuPaintCaseResult result;
    result.name = c.name;
    const auto fail = [&](const QString& why) {
        result.failure = why;
        return result;
    };
    // 1. The CPU reference.
    paint::ChannelStack cpu(paint::PaintChannel::Diffuse, kSide, c.format);
    const Layers cpuLayers = fillStack(cpu, c.blend);
    cpu.recompositeAll();
    const Snapshot cpuStart = snapshotOf(cpu.layer(cpuLayers.top)->texels);
    const Snapshot cpuCompositeStart = snapshotOf(cpu.composite());
    {
        paint::PaintStroke stroke(cpu, cpuLayers.top, f.mesh, *f.bvh, f.coverage, settingsFor(c), f.camera);
        if (!stroke.begin()) {
            return fail(QStringLiteral("the CPU stroke refused to begin"));
        }
        stroke.setDeferred(true);
        const std::vector<input::PointerSample> samples = strokeSamples();
        for (std::size_t first = 0; first < samples.size(); first += kBatch) {
            for (std::size_t i = first; i < std::min(samples.size(), first + kBatch); ++i) {
                stroke.add(samples[i], kViewport);
            }
            stroke.resolve();
        }
        if (!stroke.finish("cpu")) {
            return fail(QStringLiteral("the CPU stroke changed nothing"));
        }
        cpu.updateComposite();
    }
    // 2. The GPU, and 3. again.
    GpuRun gpu = gpuStroke(c, f, viewport);
    if (!gpu.failure.isEmpty()) {
        return fail(gpu.failure);
    }
    GpuRun again = gpuStroke(c, f, viewport);
    if (!again.failure.isEmpty()) {
        return fail(again.failure);
    }
    const paint::TiledTexture& painted = gpu.stack->layer(gpu.layers.top)->texels;
    const Snapshot layerAfter = snapshotOf(painted);
    const Snapshot compositeAfter = snapshotOf(gpu.stack->composite());
    if (!sameAs(again.stack->layer(again.layers.top)->texels, layerAfter) ||
        !sameAs(again.stack->composite(), compositeAfter)) {
        return fail(QStringLiteral("two GPU runs of the same stroke differ"));
    }
    // GPU against CPU.
    const Difference layer = compare(cpu.layer(cpuLayers.top)->texels, painted, cpuStart, c.format);
    const Difference composite =
        compare(cpu.composite(), gpu.stack->composite(), cpuCompositeStart, c.format);
    result.summary = QStringLiteral("layer %1; composite %2").arg(describe(layer), describe(composite));
    if (layer.painted == 0) {
        return fail(QStringLiteral("nothing was painted"));
    }
    if (!withinTolerance(layer) || !withinTolerance(composite)) {
        return fail(QStringLiteral("GPU and CPU differ beyond the tolerance (%1)").arg(result.summary));
    }
    // Display.
    if (c.display) {
        if (const QString problem = checkDisplay(gpu, viewport); !problem.isEmpty()) {
            return fail(problem);
        }
    }
    // Undo and redo against what the GPU held, the composite remade by the GPU.
    gpu.delta->undo();
    gpu.textures->flush(*gpu.stack, nullptr, {}, 0);
    if (!sameAs(painted, gpu.layerBefore) || !sameAs(gpu.stack->composite(), gpu.compositeBefore)) {
        return fail(
            QStringLiteral("undo did not restore the layer and composite bit for bit: layer %1; composite %2")
                .arg(firstDifference(painted, gpu.layerBefore),
                     firstDifference(gpu.stack->composite(), gpu.compositeBefore)));
    }
    gpu.delta->redo();
    gpu.textures->flush(*gpu.stack, nullptr, {}, 0);
    if (!sameAs(painted, layerAfter) || !sameAs(gpu.stack->composite(), compositeAfter)) {
        return fail(QStringLiteral("redo did not restore the stroke bit for bit: layer %1; composite %2")
                        .arg(firstDifference(painted, layerAfter),
                             firstDifference(gpu.stack->composite(), compositeAfter)));
    }
    return result;
}

std::vector<Case> cases() {
    const TextureFormat srgb8{PixelType::UInt8, 4, ColorSpace::Srgb};
    const TextureFormat grey8{PixelType::UInt8, 2, ColorSpace::Linear};
    const TextureFormat rgba16{PixelType::UInt16, 4, ColorSpace::Linear};
    const TextureFormat rgbaF{PixelType::Float32, 4, ColorSpace::Linear};
    const TextureFormat greyF{PixelType::Float32, 2, ColorSpace::Linear};
    const std::array<std::pair<const char*, TextureFormat>, 5> formats{
        {{"srgb8", srgb8}, {"grey8", grey8}, {"rgba16", rgba16}, {"float", rgbaF}, {"greyfloat", greyF}}};
    const std::array<std::pair<const char*, PaintBrushKind>, 6> brushes{
        {{"paint", PaintBrushKind::Paint},
         {"airbrush", PaintBrushKind::Airbrush},
         {"dry", PaintBrushKind::DryBrush},
         {"clone", PaintBrushKind::Clone},
         {"projection", PaintBrushKind::Projection},
         {"erase", PaintBrushKind::Eraser}}};
    std::vector<Case> out;
    for (const auto& [formatName, format] : formats) {
        for (const auto& [brushName, brush] : brushes) {
            Case c;
            c.name = QStringLiteral("%1 %2").arg(QLatin1String(brushName), QLatin1String(formatName));
            c.brush = brush;
            c.format = format;
            c.display = brush == PaintBrushKind::Paint;
            out.push_back(c);
        }
        Case stamp;
        stamp.name = QStringLiteral("paint stamp %1").arg(QLatin1String(formatName));
        stamp.format = format;
        stamp.stamp = true;
        out.push_back(stamp);
        Case stencil;
        stencil.name = QStringLiteral("paint stencil %1").arg(QLatin1String(formatName));
        stencil.format = format;
        stencil.stencil = true;
        out.push_back(stencil);
    }
    for (const auto& [formatName, format] : {std::pair{"srgb8", srgb8}, std::pair{"float", rgbaF}}) {
        for (const auto& [brushName, brush] :
             {std::pair{"paint", PaintBrushKind::Paint}, std::pair{"airbrush", PaintBrushKind::Airbrush}}) {
            Case c;
            c.name = QStringLiteral("%1 islands %2").arg(QLatin1String(brushName), QLatin1String(formatName));
            c.brush = brush;
            c.format = format;
            c.tight = true;
            out.push_back(c);
        }
    }
    for (const BlendMode mode : paint::allBlendModes()) {
        for (const auto& [formatName, format] : {std::pair{"srgb8", srgb8}, std::pair{"float", rgbaF}}) {
            Case c;
            c.name = QStringLiteral("blend %1 %2")
                         .arg(QString::fromUtf8(paint::blendModeId(mode).data(),
                                                static_cast<qsizetype>(paint::blendModeId(mode).size())),
                              QLatin1String(formatName));
            c.format = format;
            c.blend = mode;
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

std::vector<GpuPaintCaseResult> runGpuPaintCases(VulkanViewport& viewport) {
    const std::unique_ptr<Fixture> fixture = makeFixture(false);
    const std::unique_ptr<Fixture> tight = makeFixture(true);
    std::vector<GpuPaintCaseResult> results;
    // CUMADH_GPU_PAINT_CASES=<text>: only the cases whose name holds it (diagnosis).
    const QString only = qEnvironmentVariable("CUMADH_GPU_PAINT_CASES");
    for (const Case& c : cases()) {
        if (!only.isEmpty() && !c.name.contains(only)) {
            continue;
        }
        // The cases run on the UI thread, which waits for each readback: let it handle its
        // events between them, so the window never looks hung to the system (a window the
        // system thinks hung can have its presentation, and so the render thread, held up).
        QCoreApplication::processEvents();
        results.push_back(runCase(c, c.tight ? *tight : *fixture, viewport));
        const GpuPaintCaseResult& r = results.back();
        spdlog::info("GPU paint case '{}': {} {}", r.name.toStdString(),
                     r.failure.isEmpty() ? "pass" : "FAIL",
                     (r.failure.isEmpty() ? r.summary : r.failure).toStdString());
    }
    return results;
}

} // namespace cumadh::app
