#include "bake/bake_maps.h"

#include "bake/occlusion.h"
#include "bake/target_surface.h"
#include "bake/uv_raster.h"
#include "core/math/worker_pool.h"
#include "core/multires/multires_mesh.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

namespace cumadh::bake {

uint32_t channelsOf(MapKind kind) {
    switch (kind) {
    case MapKind::TangentNormal:
    case MapKind::ObjectNormal:
    case MapKind::VectorDisplacement: return 3;
    case MapKind::Displacement:
    case MapKind::AmbientOcclusion:
    case MapKind::Cavity: return 1;
    }
    return 1;
}

bool levelsInput(const MultiresMesh& mesh, std::size_t targetLevel, std::size_t sourceLevel, BakeInput& input,
                 BakeSettings& settings, std::string& error) {
    if (sourceLevel >= mesh.levelCount() || targetLevel > sourceLevel) {
        error = "the source level must exist and not be below the target level";
        return false;
    }
    if (!mesh.isCurrent(sourceLevel)) {
        error = "the source level is waiting to be re-smoothed";
        return false;
    }
    input.target = &mesh.level(targetLevel);
    input.source = &mesh.level(sourceLevel);
    settings.smoothSteps = static_cast<uint32_t>(sourceLevel - targetLevel);
    return true;
}

namespace {

// What one texel sample contributes to every map, given the target point and its source
// point. `values` gets channelsOf(kind) floats per map, back to back.
struct SampleContext {
    const BakeSettings& settings;
    const SourceSurface& source;
    std::vector<float> reach; // per map: AO max distance or cavity reach
    float bias;
};

void evaluateSample(const SampleContext& context, const TargetSample& target, const SourcePoint& at,
                    uint64_t seed, float* values) {
    const std::vector<MapRequest>& maps = context.settings.maps;
    const Vec3 targetNormal = normalize(target.frame.normal);
    for (std::size_t m = 0; m < maps.size(); ++m) {
        const MapRequest& map = maps[m];
        const uint64_t mapSeed = seed ^ (uint64_t{m} * 0x9e3779b97f4a7c15ull);
        switch (map.kind) {
        case MapKind::TangentNormal:
        case MapKind::ObjectNormal: {
            const Vec3 n = at.hit ? at.normal : targetNormal;
            const Vec3 colour = map.kind == MapKind::TangentNormal
                                    ? normalToColour(encodeTangentNormal(target.frame, n), map.green)
                                    : normalToColour(n, GreenChannel::OpenGL);
            values[0] = map.flipRed ? 1.0f - colour.x : colour.x;
            values[1] = colour.y;
            values[2] = colour.z;
            values += 3;
            break;
        }
        case MapKind::Displacement:
            *values++ = at.hit ? dot(at.position - target.position, targetNormal) : 0.0f;
            break;
        case MapKind::VectorDisplacement: {
            const Vec3 d = at.hit ? at.position - target.position : Vec3{};
            const Vec3 v =
                encodeVectorDisplacement(map.vectorSpace, d, target, context.settings.objectToWorld);
            values[0] = v.x;
            values[1] = v.y;
            values[2] = v.z;
            values += 3;
            break;
        }
        case MapKind::AmbientOcclusion:
            *values++ = at.hit ? ambientOcclusion(context.source, at, map.rays, context.reach[m],
                                                  context.bias, mapSeed)
                               : 1.0f;
            break;
        case MapKind::Cavity:
            *values++ =
                at.hit ? cavity(context.source, at, map.rays, context.reach[m], context.bias, mapSeed) : 0.5f;
            break;
        }
    }
}

// Writes the raw displacement h as midpoint + scale * h, choosing the scale if asked to
// normalise (over every tile, so tiles agree).
void scaleDisplacement(BakedMap& map) {
    if (map.request.normalise) {
        float largest = 0.0f;
        for (const BakedTile& tile : map.tiles) {
            const std::vector<float>& pixels = tile.pixels();
            for (std::size_t i = 0; i < tile.coverage.size(); ++i) {
                if (tile.coverage[i] == Coverage::Surface) {
                    largest = std::max(largest, std::fabs(pixels[i]));
                }
            }
        }
        map.midpoint = 0.5f;
        map.scale = largest > 0.0f ? 0.5f / largest : 1.0f;
    } else {
        map.midpoint = map.request.midpoint;
        map.scale = map.request.scale;
    }
    for (BakedTile& tile : map.tiles) {
        std::vector<float>& pixels = tile.pixels();
        for (std::size_t i = 0; i < tile.coverage.size(); ++i) {
            if (tile.coverage[i] == Coverage::Surface) {
                pixels[i] = map.midpoint + map.scale * pixels[i];
            }
        }
    }
}

bool settingsError(const BakeInput& input, const BakeSettings& settings, std::string& error) {
    if (input.target == nullptr || input.source == nullptr) {
        error = "no target or no source mesh";
    } else if (settings.maps.empty()) {
        error = "no map requested";
    } else if (settings.width == 0 || settings.height == 0 || settings.width > 16384 ||
               settings.height > 16384) {
        error = "the image size must be 1 to 16384 texels";
    } else if (settings.supersampling == 0 || settings.supersampling > 8) {
        error = "supersampling must be 1 to 8";
    } else if (std::any_of(settings.udims.begin(), settings.udims.end(), [](uint32_t u) {
                   return u > uint32_t{kLastUdim} || !validUdim(static_cast<int>(u));
               })) {
        error = "UDIM tiles are numbered 1001 to 9999";
    }
    return !error.empty();
}

} // namespace

BakeResult bakeMaps(const BakeInput& input, const BakeSettings& settings, const BakeControl& control) {
    BakeResult result;
    if (settingsError(input, settings, result.error)) {
        return result;
    }
    TargetSurface target;
    const uint32_t steps = settings.smoothTarget ? settings.smoothSteps : 0;
    if (!buildTargetSurface(*input.target, steps, settings.smoothTargetUVs || !settings.smoothTarget, target,
                            result.error)) {
        return result;
    }

    result.method = settings.method;
    if (result.method == Method::Subdivision && !sharesTopology(target, *input.source)) {
        result.method = Method::RayCasting;
        result.note = "the source does not have the subdivided target's topology: ray casting instead";
    }
    const bool needRays = result.method == Method::RayCasting ||
                          std::any_of(settings.maps.begin(), settings.maps.end(), [](const MapRequest& m) {
                              return m.kind == MapKind::AmbientOcclusion || m.kind == MapKind::Cavity;
                          });
    SourceSurface source;
    if (!buildSourceSurface(*input.source, needRays, source, result.error)) {
        return result;
    }
    if (result.method == Method::RayCasting) {
        result.searchDistance = settings.searchDistance > 0.0f
                                    ? settings.searchDistance
                                    : bestGuessSearchDistance(boundsOf(target.mesh.positions), source.bounds);
    }

    const float sourceDiagonal = length(source.bounds.size());
    SampleContext context{settings, source, {}, 1e-5f * sourceDiagonal};
    uint32_t valueCount = 0;
    for (const MapRequest& map : settings.maps) {
        const float fallback = map.kind == MapKind::Cavity ? 0.02f : 0.25f;
        context.reach.push_back(map.distance > 0.0f ? map.distance : fallback * sourceDiagonal);
        valueCount += channelsOf(map.kind);
    }

    std::vector<UdimCoordinates> tiles;
    if (settings.udims.empty()) {
        tiles = tilesTouched(target);
    } else {
        for (const uint32_t udim : settings.udims) {
            tiles.push_back(*udimCoordinates(static_cast<int>(udim))); // checked by settingsError
        }
    }
    if (tiles.empty()) { // or the bake "succeeds" with no file written (audit 2026-11-25)
        result.error = "the target's UVs lie outside every UDIM tile (u from 0 to 10, v from 0)";
        return result;
    }
    for (const MapRequest& map : settings.maps) {
        BakedMap baked;
        baked.request = map;
        for (const UdimCoordinates tile : tiles) {
            std::optional<BakedTile> image =
                BakedTile::create(tile, settings.width, settings.height, channelsOf(map.kind), result.error);
            if (!image) {
                return result;
            }
            baked.tiles.push_back(std::move(*image));
        }
        result.maps.push_back(std::move(baked));
    }

    WorkerPool pool(settings.threads);
    const uint64_t totalRows = uint64_t{settings.height} * tiles.size();
    uint64_t rowsDone = 0;
    std::atomic<uint64_t> samples{0};
    std::atomic<uint64_t> misses{0};
    const uint32_t batch = std::max(4u * pool.threads(), 8u);
    for (std::size_t t = 0; t < tiles.size(); ++t) {
        const TileRaster raster(target, tiles[t], settings.width, settings.height);
        const auto udim = static_cast<uint32_t>(tiles[t].number());
        for (uint32_t firstRow = 0; firstRow < settings.height; firstRow += batch) {
            if (control.cancel != nullptr && control.cancel->load()) {
                result.cancelled = true;
                result.error = "cancelled";
                return result;
            }
            const uint32_t rows = std::min(batch, settings.height - firstRow);
            pool.parallelFor(rows, 2, [&](std::size_t begin, std::size_t end) {
                std::vector<TexelSample> texelSamples;
                std::vector<float> sum(valueCount);
                std::vector<float> one(valueCount);
                uint64_t localSamples = 0;
                uint64_t localMisses = 0;
                for (std::size_t r = begin; r < end; ++r) {
                    const uint32_t y = firstRow + static_cast<uint32_t>(r);
                    for (uint32_t x = 0; x < settings.width; ++x) {
                        texelSamples.clear();
                        if (!raster.texelSamples(x, y, settings.supersampling, texelSamples)) {
                            continue;
                        }
                        std::fill(sum.begin(), sum.end(), 0.0f);
                        for (uint32_t s = 0; s < texelSamples.size(); ++s) {
                            const TargetSample sample =
                                sampleTarget(target, texelSamples[s].triangle, texelSamples[s].bary);
                            const SourcePoint at =
                                result.method == Method::Subdivision
                                    ? correspondBySubdivision(target, source, sample)
                                    : correspondByRay(source, sample, result.searchDistance, settings.choice);
                            localMisses += at.hit ? 0 : 1;
                            evaluateSample(context, sample, at, sampleSeed(settings.seed, udim, x, y, s),
                                           one.data());
                            for (uint32_t i = 0; i < valueCount; ++i) {
                                sum[i] += one[i];
                            }
                        }
                        localSamples += texelSamples.size();
                        const float inverse = 1.0f / static_cast<float>(texelSamples.size());
                        uint32_t offset = 0;
                        for (BakedMap& map : result.maps) {
                            BakedTile& image = map.tiles[t];
                            float* texel = image.texel(x, y);
                            const uint32_t channels = image.channels();
                            for (uint32_t c = 0; c < channels; ++c) {
                                texel[c] = sum[offset + c] * inverse;
                            }
                            offset += channels;
                            image.coverage[image.texelIndex(x, y)] = Coverage::Surface;
                        }
                    }
                }
                samples += localSamples;
                misses += localMisses;
            });
            rowsDone += rows;
            if (control.progress) {
                control.progress(static_cast<double>(rowsDone) / static_cast<double>(totalRows));
            }
        }
    }

    for (BakedMap& map : result.maps) {
        if (map.request.kind == MapKind::Displacement) {
            scaleDisplacement(map);
        }
        for (BakedTile& image : map.tiles) {
            padTile(image, settings.padding);
        }
    }
    result.samples = samples.load();
    result.misses = misses.load();
    result.ok = true;
    return result;
}

} // namespace cumadh::bake
