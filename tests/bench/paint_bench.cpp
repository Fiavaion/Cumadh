// cumadh_paint_bench: the CPU cost of painting at 8 k (PRD M4 "8 k paint stroke latency
// <= 32 ms"; ADR-019). Headless: no window, no GPU upload (that comes with the viewport
// slice), so the numbers are the CPU part of the latency.
//
// Scene: a gently wavy plane of n x n quads (1 M faces by default) over [0, 1]^2, its
// four quadrants unwrapped as four UV islands with a margin (so seams and padding are
// exercised), one UDIM tile of `side` texels (8192). A camera frames the plane in a
// 1920 x 1080 viewport. Each stroke is a synthetic 200 Hz pen moving 10 pixels a sample
// along a wave, with the brush's default spacing (0.1 x radius): about two dabs per
// sample. A batch is what a stroke worker does per pen sample: the sample's dabs, then
// the composite of the tiles they dirtied.
//
// Reported (JSON, one object): setup times (mesh, BVH, UV coverage), per-dab milliseconds
// and per-batch milliseconds (dabs + composite) as p50 / p95 / max, texels per dab, the
// tiles a stroke touched and its undo record's size, per brush.
//
//   cumadh_paint_bench [--side 8192] [--quads 1000] [--strokes 5] [--samples 100]
//                   [--size 50] [--threads 0] [--brush paint|airbrush|all] [--batch 0]
//
// --batch k > 0 resolves the dabs of k pen samples together, as the stroke worker does per
// batch (PaintStroke::setDeferred, "Batches" in paint/paint_stroke.h): batchMs is then
// the time of k samples.
//
// --gpu-front 1 times the GPU painter's CPU half instead (paint/gpu_paint_stroke.h, ADR-023):
// per batch the GpuWork it builds (faces, triangles, tile slots, the packed pass, the
// composite and display lists), with no GPU: what the stroke worker spends per batch on the
// GPU path. Phases: find (faces), prepare (triangles and slots), pack; and the job's size.

#include "core/bvh/base_bvh.h"
#include "core/bvh/level_bvh.h"
#include "core/math/worker_pool.h"
#include "core/mesh/mesh.h"
#include "core/scene/camera.h"
#include "paint/gpu_paint_stroke.h"
#include "paint/gpu_tile_cache.h"
#include "paint/paint_stroke.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::paint;

namespace {

using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

struct Options {
    int side = 8192;
    uint32_t quads = 1000; // per side: 1 M faces
    int strokes = 5;
    int samples = 100;
    float size = 50.0f;
    unsigned threads = 0;
    std::string brush = "all";
    int batch = 0;
    bool gpuFront = false;
};

Options parse(int argc, char** argv) {
    Options o;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string key = argv[i];
        const char* value = argv[i + 1];
        if (key == "--side") {
            o.side = std::atoi(value);
        } else if (key == "--quads") {
            o.quads = static_cast<uint32_t>(std::atoi(value));
        } else if (key == "--strokes") {
            o.strokes = std::atoi(value);
        } else if (key == "--samples") {
            o.samples = std::atoi(value);
        } else if (key == "--size") {
            o.size = static_cast<float>(std::atof(value));
        } else if (key == "--threads") {
            o.threads = static_cast<unsigned>(std::atoi(value));
        } else if (key == "--brush") {
            o.brush = value;
        } else if (key == "--batch") {
            o.batch = std::atoi(value);
        } else if (key == "--gpu-front") {
            o.gpuFront = std::atoi(value) != 0;
        }
    }
    return o;
}

// The wavy plane with four UV islands, one per quadrant, 0.48 wide with 0.01 margins.
Mesh makeBenchPlane(uint32_t n) {
    Mesh mesh;
    mesh.positions.reserve(static_cast<std::size_t>(n + 1) * (n + 1));
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = static_cast<float>(i) / static_cast<float>(n);
            const float y = static_cast<float>(j) / static_cast<float>(n);
            mesh.positions.push_back({x, y, 0.01f * std::sin(12.0f * x) * std::cos(9.0f * y)});
        }
    }
    mesh.faces.reserve(static_cast<std::size_t>(n) * n);
    mesh.corners.reserve(static_cast<std::size_t>(n) * n * 4);
    mesh.uvs.reserve(static_cast<std::size_t>(n) * n * 4);
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t corners[4] = {j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1,
                                         (j + 1) * (n + 1) + i};
            mesh.addFace({corners[0], corners[1], corners[2], corners[3]});
            const float qx = i < n / 2 ? 0.0f : 0.5f;
            const float qy = j < n / 2 ? 0.0f : 0.5f;
            for (const uint32_t v : corners) {
                const Vec3 p = mesh.positions[v];
                mesh.uvs.push_back({qx + 0.01f + (p.x - qx) * 0.96f, qy + 0.01f + (p.y - qy) * 0.96f});
            }
        }
    }
    return mesh;
}

struct Percentiles {
    double p50 = 0;
    double p95 = 0;
    double max = 0;
};

Percentiles percentiles(std::vector<double> v) {
    Percentiles p;
    if (v.empty()) {
        return p;
    }
    std::sort(v.begin(), v.end());
    const auto at = [&v](double q) {
        return v[std::min(v.size() - 1,
                          static_cast<std::size_t>(std::ceil(q * static_cast<double>(v.size())) - 1))];
    };
    p.p50 = at(0.5);
    p.p95 = at(0.95);
    p.max = v.back();
    return p;
}

std::string jsonOf(const Percentiles& p) {
    char buffer[160];
    std::snprintf(buffer, sizeof buffer, "{\"p50\": %.3f, \"p95\": %.3f, \"max\": %.3f}", p.p50, p.p95,
                  p.max);
    return buffer;
}

} // namespace

int main(int argc, char** argv) {
    const Options options = parse(argc, argv);
    WorkerPool pool(options.threads);

    auto started = Clock::now();
    const Mesh mesh = makeBenchPlane(options.quads);
    const double meshMs = msSince(started);
    started = Clock::now();
    const auto base = std::make_shared<const BaseBvh>(mesh);
    const std::shared_ptr<LevelBvh> bvh = LevelBvh::build(base, mesh, mesh, 0);
    const double bvhMs = msSince(started);
    started = Clock::now();
    const UvCoverage coverage = UvCoverage::build(mesh, options.side, &pool);
    const double coverageMs = msSince(started);
    if (!bvh) {
        std::fprintf(stderr, "BVH build failed\n");
        return 1;
    }

    const Vec2 viewport{1920.0f, 1080.0f};
    Camera camera;
    camera.focus = {0.5f, 0.5f, 0.0f};
    camera.pivot = camera.focus;
    camera.distance = 1.0f / (2.0f * std::tan(camera.fieldOfViewY * 0.5f)); // the plane fills the height

    std::printf("{\n  \"side\": %d, \"faces\": %u, \"threads\": %u, \"brushSizePx\": %.1f,\n", options.side,
                mesh.faceCount(), pool.threads(), static_cast<double>(options.size));
    std::printf("  \"setupMs\": {\"mesh\": %.1f, \"bvh\": %.1f, \"uvCoverage\": %.1f},\n", meshMs, bvhMs,
                coverageMs);
    std::printf("  \"samplesPerBatch\": %d,\n", std::max(1, options.batch));
    std::printf("  \"coverageMB\": %.1f,\n  \"brushes\": [\n",
                static_cast<double>(coverage.byteSize()) / 1048576.0);

    std::vector<PaintBrushKind> brushes;
    if (options.brush == "all" || options.brush == "paint") {
        brushes.push_back(PaintBrushKind::Paint);
    }
    if (options.brush == "all" || options.brush == "airbrush") {
        brushes.push_back(PaintBrushKind::Airbrush);
    }
    for (std::size_t b = 0; b < brushes.size(); ++b) {
        ChannelStack stack(PaintChannel::Diffuse, options.side);
        const uint32_t layer = stack.addLayer("bench");
        PaintSettings settings;
        settings.brush = brushes[b];
        settings.preset = defaultPaintPreset(brushes[b]);
        settings.preset.size = options.size;
        settings.colour = {0.8f, 0.2f, 0.1f, 1.0f};
        std::vector<double> dabMs;
        std::vector<double> batchMs;
        std::vector<double> compositeMs;
        std::vector<double> finishMs;
        double findMs = 0.0;
        double prepareMs = 0.0;
        double paintMs = 0.0;
        uint64_t dabs = 0;
        uint64_t texels = 0;
        std::size_t tiles = 0;
        std::size_t undoBytes = 0;
        if (options.gpuFront) {
            // The GPU path's CPU half: build each batch's work and drop it.
            GpuTileCache cache(stack.format(),
                               std::make_shared<GpuMemoryBudget>(uint64_t{1} << 36, uint64_t{1} << 34));
            double words = 0.0;
            double uploads = 0.0;
            for (int s = 0; s < options.strokes; ++s) {
                GpuPaintStroke stroke(stack, layer, mesh, *bvh, coverage, settings, camera, cache, &pool);
                if (!stroke.begin()) {
                    std::fprintf(stderr, "stroke refused\n");
                    return 1;
                }
                const float y0 =
                    540.0f +
                    (static_cast<float>(s) - static_cast<float>(options.strokes - 1) * 0.5f) * 120.0f;
                for (int i = 0; i < options.samples; ++i) {
                    input::PointerSample sample;
                    sample.timeSeconds = 0.005 * i;
                    const float t = static_cast<float>(i) * 10.0f;
                    sample.position = {460.0f + t, y0 + 60.0f * std::sin(t * 0.01f)};
                    sample.pressure = 0.8f;
                    const auto batchStart = Clock::now();
                    stroke.add(sample, viewport);
                    if (options.batch > 0 && (i + 1) % options.batch != 0) {
                        continue;
                    }
                    GpuWork work;
                    stroke.build(work);
                    batchMs.push_back(msSince(batchStart));
                    for (const GpuPaintPass& pass : work.passes) {
                        words += static_cast<double>(pass.words.size());
                    }
                    uploads += static_cast<double>(work.uploadBytes.size());
                }
                for (const float ms : stroke.stats().dabMilliseconds) {
                    dabMs.push_back(ms);
                }
                findMs += stroke.stats().findMs;
                prepareMs += stroke.stats().prepareMs;
                paintMs += stroke.stats().paintMs;
                dabs += stroke.stats().hits;
                stroke.abandon();
            }
            const double perDab = dabs > 0 ? 1.0 / static_cast<double>(dabs) : 0.0;
            const double batches = std::max<double>(1.0, static_cast<double>(batchMs.size()));
            std::printf("    {\"brush\": \"%s\", \"gpuFront\": true, \"dabs\": %llu,\n",
                        std::string(paintBrushId(brushes[b])).c_str(), static_cast<unsigned long long>(dabs));
            std::printf("     \"batchMs\": %s,\n     \"dabPhaseMeanMs\": {\"find\": %.3f, \"prepare\": %.3f, "
                        "\"pack\": %.3f},\n",
                        jsonOf(percentiles(batchMs)).c_str(), findMs * perDab, prepareMs * perDab,
                        paintMs * perDab);
            std::printf("     \"passKBPerBatch\": %.1f, \"uploadKBPerBatch\": %.1f}%s\n",
                        words * 4.0 / 1024.0 / batches, uploads / 1024.0 / batches,
                        b + 1 < brushes.size() ? "," : "");
            continue;
        }
        for (int s = 0; s < options.strokes; ++s) {
            PaintStroke stroke(stack, layer, mesh, *bvh, coverage, settings, camera, &pool);
            stroke.setDeferred(options.batch > 0);
            if (!stroke.begin()) {
                std::fprintf(stderr, "stroke refused\n");
                return 1;
            }
            const float y0 =
                540.0f + (static_cast<float>(s) - static_cast<float>(options.strokes - 1) * 0.5f) * 120.0f;
            for (int i = 0; i < options.samples; ++i) {
                input::PointerSample sample;
                sample.timeSeconds = 0.005 * i;
                const float t = static_cast<float>(i) * 10.0f;
                sample.position = {460.0f + t, y0 + 60.0f * std::sin(t * 0.01f)};
                sample.pressure = 0.8f;
                if (options.batch > 0 && (i + 1) % options.batch != 0) {
                    stroke.add(sample, viewport); // collected; resolved with the batch's last sample
                    continue;
                }
                const auto batchStart = Clock::now();
                stroke.add(sample, viewport);
                stroke.resolve();
                const auto compositeStart = Clock::now();
                stack.updateComposite(&pool);
                compositeMs.push_back(msSince(compositeStart));
                batchMs.push_back(msSince(batchStart));
            }
            const auto finishStart = Clock::now();
            std::unique_ptr<PaintStrokeDelta> delta = stroke.finish("bench");
            stack.updateComposite(&pool);
            finishMs.push_back(msSince(finishStart));
            for (const float ms : stroke.stats().dabMilliseconds) {
                dabMs.push_back(ms);
            }
            findMs += stroke.stats().findMs;
            prepareMs += stroke.stats().prepareMs;
            paintMs += stroke.stats().paintMs;
            dabs += stroke.stats().hits;
            texels += stroke.stats().texelsPainted;
            if (delta) {
                tiles += delta->changes().size();
                undoBytes += delta->byteSize();
            }
        }
        std::printf("    {\"brush\": \"%s\", \"strokes\": %d, \"dabs\": %llu, \"texelsPerDab\": %.0f,\n",
                    std::string(paintBrushId(brushes[b])).c_str(), options.strokes,
                    static_cast<unsigned long long>(dabs),
                    dabs > 0 ? static_cast<double>(texels) / static_cast<double>(dabs) : 0.0);
        std::printf(
            "     \"dabMs\": %s,\n     \"batchMs\": %s,\n     \"compositeMs\": %s,\n     \"finishMs\": %s,\n",
            jsonOf(percentiles(dabMs)).c_str(), jsonOf(percentiles(batchMs)).c_str(),
            jsonOf(percentiles(compositeMs)).c_str(), jsonOf(percentiles(finishMs)).c_str());
        const double perDab = dabs > 0 ? 1.0 / static_cast<double>(dabs) : 0.0;
        std::printf("     \"dabPhaseMeanMs\": {\"find\": %.3f, \"prepare\": %.3f, \"paint\": %.3f},\n",
                    findMs * perDab, prepareMs * perDab, paintMs * perDab);
        std::printf("     \"tilesPerStroke\": %.1f, \"undoMBPerStroke\": %.2f, \"layerMB\": %.1f}%s\n",
                    static_cast<double>(tiles) / options.strokes,
                    static_cast<double>(undoBytes) / options.strokes / 1048576.0,
                    static_cast<double>(stack.byteSize()) / 1048576.0, b + 1 < brushes.size() ? "," : "");
    }
    std::printf("  ]\n}\n");
    return 0;
}
