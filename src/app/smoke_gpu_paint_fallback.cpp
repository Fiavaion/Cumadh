// The fallback cases of `cumadh --smoke-gpu-paint` (smoke_gpu_paint.h; ARCHITECTURE ADR-023 (a)):
// a GPU stroke that cannot go on is painted on the CPU, through the app's own PaintStrokeJob,
// and the document is then exactly what the CPU path paints.

#include "app/paint_stroke_job.h"
#include "app/paint_textures.h"
#include "app/smoke_gpu_paint.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/math/worker_pool.h"
#include "core/mesh/mesh.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/camera.h"
#include "paint/paint_stroke.h"
#include "render/texture_data.h"

#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace cumadh::app {
namespace {

constexpr int kSide = 1024;
constexpr int kUdim = kFirstUdim;
constexpr Vec2 kViewport{800.0f, 600.0f};
const paint::TextureFormat kFormat{PixelType::UInt8, 4, ColorSpace::Srgb};

Mesh plane() {
    Mesh mesh;
    constexpr uint32_t n = 40;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = static_cast<float>(i) / static_cast<float>(n);
            const float y = static_cast<float>(j) / static_cast<float>(n);
            mesh.positions.push_back({x, y, 0.02f * std::sin(7.0f * x)});
        }
    }
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t quad[4] = {j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1,
                                      (j + 1) * (n + 1) + i};
            mesh.addFace(quad);
            for (const uint32_t v : quad) {
                mesh.uvs.push_back(
                    {0.02f + 0.96f * mesh.positions[v].x, 0.02f + 0.96f * mesh.positions[v].y});
            }
        }
    }
    return mesh;
}

uint32_t fill(paint::ChannelStack& stack) {
    const uint32_t layer = stack.addLayer("paint");
    for (uint32_t index = 40; index < 200; index += 3) {
        paint::Tile& tile = stack.layer(layer)->texels.obtain({kUdim, index});
        for (int texel = 0; texel < paint::kTileTexels; ++texel) {
            tile.store(texel, {0.2f, 0.6f, 0.4f, 0.5f + 0.4f * static_cast<float>(texel % 7) / 7.0f});
        }
    }
    stack.recompositeAll();
    return layer;
}

paint::PaintSettings settings() {
    paint::PaintSettings s;
    s.brush = paint::PaintBrushKind::Paint;
    s.preset = paint::defaultPaintPreset(paint::PaintBrushKind::Paint);
    s.preset.size = 80.0f;
    s.colour = {0.1f, 0.3f, 0.9f, 1.0f};
    return s;
}

std::vector<input::PointerSample> samples() {
    std::vector<input::PointerSample> out;
    for (int i = 0; i < 30; ++i) {
        input::PointerSample s;
        s.timeSeconds = 5.0 + 0.005 * i;
        s.position = {150.0f + 18.0f * static_cast<float>(i),
                      300.0f + 80.0f * std::sin(0.2f * static_cast<float>(i))};
        s.pressure = 0.8f;
        s.phase = i == 0 ? input::PointerPhase::Press : input::PointerPhase::Move;
        s.buttons = 1;
        out.push_back(s);
    }
    return out;
}

Camera camera() {
    Camera c;
    c.focus = {0.5f, 0.5f, 0.0f};
    c.pivot = c.focus;
    c.distance = 1.6f;
    return c;
}

// `budget`: a pool too small for the stroke; else a sink that drops every job, as a render
// thread that has gone does.
// After a fallback every block of the texture shows the document's composite (M4 review F4:
// tiles the GPU stroke showed must be shown again from the document, not left as the GPU
// painted them): level 0 of each 64 x 64 block against the CPU's conversion of the composite.
QString checkWholeDisplay(const paint::ChannelStack& stack, const PaintChannelTextures& textures,
                          VulkanViewport& viewport) {
    const std::shared_ptr<const render::LiveTexture> texture = textures.texture(kUdim);
    if (!texture) {
        return QStringLiteral("the channel has no texture");
    }
    const int perSide = kSide / paint::kTileSide;
    for (uint32_t index = 0; index < static_cast<uint32_t>(perSide * perSide); ++index) {
        const paint::TileKey key{kUdim, index};
        const int bx = static_cast<int>(index) % perSide;
        const int by = static_cast<int>(index) / perSide;
        std::vector<render::TextureRegion> regions;
        std::array<float, 4> top{};
        render::blockLevels(compositeBlock(stack, key), bx, by, true, regions, top);
        const render::TextureRegion& level0 = regions.front();
        std::vector<std::byte> read;
        QString error;
        if (!viewport.readLiveTexture(texture, 0, level0.x, level0.y, level0.width, level0.height, read,
                                      &error)) {
            return error;
        }
        if (read != level0.bytes) {
            return QStringLiteral("block (%1, %2) shows what the GPU painted, not the document")
                .arg(bx)
                .arg(by);
        }
    }
    return {};
}

GpuPaintCaseResult fallback(bool budget, VulkanViewport& viewport) {
    GpuPaintCaseResult result;
    result.name = budget ? QStringLiteral("fallback budget") : QStringLiteral("fallback lost");
    auto mesh = std::make_shared<MultiresMesh>(plane());
    if (mesh->levelBvh(0) == nullptr) {
        result.failure = QStringLiteral("the plane has no BVH");
        return result;
    }

    // The CPU reference on the same level and BVH.
    paint::ChannelStack cpu(paint::PaintChannel::Diffuse, kSide, kFormat);
    const uint32_t cpuLayer = fill(cpu);
    const paint::UvCoverage coverage = paint::UvCoverage::build(mesh->level(0), kSide);
    {
        paint::PaintStroke stroke(cpu, cpuLayer, mesh->level(0), *mesh->levelBvh(0), coverage, settings(),
                                  camera());
        stroke.begin();
        stroke.setDeferred(true);
        const std::vector<input::PointerSample> all = samples();
        for (std::size_t i = 0; i < all.size(); ++i) {
            stroke.add(all[i], kViewport);
            if (i % 3 == 2) {
                stroke.resolve();
            }
        }
        stroke.finish("cpu");
        cpu.updateComposite();
    }

    // The app's job, on the GPU path, made to fail.
    auto object = std::make_shared<PaintObject>();
    paint::ChannelStack* stack = object->document.addChannel(paint::PaintChannel::Diffuse, kSide, kFormat);
    const uint32_t layer = fill(*stack);
    const std::array<int, 1> udims{kUdim};
    object->textures[paint::PaintChannel::Diffuse] =
        std::make_unique<PaintChannelTextures>(*stack, udims, MaterialChannel::Diffuse);
    render::PaintEngineInfo info = viewport.paintBudget();
    if (budget) {
        // A ledger of 24 tiles a pool: fewer than the stroke paints (the cache plans by it).
        info.poolBytes = 24 * paint::tileByteSize(kFormat);
        info.ledger = std::make_shared<paint::GpuMemoryBudget>(2 * info.poolBytes, info.poolBytes);
    }
    const VulkanViewport::PaintJobSink dropping = [](std::shared_ptr<render::PaintJob>, uint64_t) {};
    object->textures[paint::PaintChannel::Diffuse]->setGpu(budget ? viewport.paintJobSink() : dropping, info);
    if (budget) { // the document as shown before the stroke (the GPU's composite, as in GPU mode)
        stack->markAllDirty();
        object->textures[paint::PaintChannel::Diffuse]->flush(*stack, nullptr, {}, 0);
    }
    std::optional<PaintFallback> notice;
    PaintStrokeJob job(object, paint::PaintChannel::Diffuse, layer, mesh, settings(), camera(), {},
                       [&notice](PaintFallback why) { notice = why; });
    WorkerPool pool;
    if (!job.begin(pool)) {
        result.failure = QStringLiteral("the job refused to begin");
        return result;
    }
    const std::vector<input::PointerSample> all = samples();
    for (std::size_t i = 0; i < all.size(); ++i) {
        job.add(all[i], kViewport);
        if (i % 3 == 2) {
            job.flush(0);
        }
    }
    const std::unique_ptr<Command> delta = job.finish("job");
    job.flush(0);
    const PaintFallback expected = budget ? PaintFallback::Budget : PaintFallback::Lost;
    if (!notice || *notice != expected || job.onGpu()) {
        result.failure = QStringLiteral("the stroke did not go on on the CPU for the expected reason");
        return result;
    }
    // The composite of the budget case was made by the GPU (within ADR-023 (c)'s tolerance of
    // the CPU's, equal on some GPUs): only the layer is compared there.
    if (!delta || !sameContent(stack->layer(layer)->texels, cpu.layer(cpuLayer)->texels) ||
        (!budget && !sameContent(stack->composite(), cpu.composite()))) {
        result.failure = QStringLiteral("the CPU's replay is not what the CPU path paints");
        return result;
    }
    if (budget) { // the dropping sink of the other case shows nothing at all
        if (const QString problem =
                checkWholeDisplay(*stack, *object->textures[paint::PaintChannel::Diffuse], viewport);
            !problem.isEmpty()) {
            result.failure = problem;
            return result;
        }
    }
    result.summary = QStringLiteral("painted on the CPU, bit for bit");
    return result;
}

} // namespace

std::vector<GpuPaintCaseResult> runGpuPaintFallbacks(VulkanViewport& viewport) {
    return {fallback(true, viewport), fallback(false, viewport)};
}

} // namespace cumadh::app
