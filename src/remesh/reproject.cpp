#include "remesh/reproject.h"

#include "bake/correspondence.h"
#include "core/math/bounds.h"
#include "core/math/parallel_for.h"
#include "core/mesh/freeze_mask.h"
#include "remesh/closest_point.h"

#include <atomic>
#include <utility>
#include <vector>

namespace cumadh::remesh {

uint64_t quadEquivalent(const Mesh& mesh) {
    uint64_t halves = 0;
    for (const Face& face : mesh.faces) {
        halves += face.cornerCount >= 3 ? face.cornerCount - 2 : 0;
    }
    return (halves + 1) / 2;
}

uint32_t automaticLevels(uint64_t baseFaces, uint64_t sourceQuads, uint32_t maxLevels) {
    uint32_t levels = 0;
    uint64_t faces = baseFaces;
    while (levels < maxLevels && faces < sourceQuads) {
        faces *= 4;
        ++levels;
    }
    return levels;
}

ReprojectResult reproject(Mesh base, const Mesh& source, const ReprojectSettings& settings,
                          const RemeshControl& control) {
    ReprojectResult result;
    bake::SourceSurface surface;
    if (!bake::buildSourceSurface(source, true, surface, result.error)) {
        return result;
    }
    const LevelBvh& sourceBvh = *surface.bvh;

    // The base's freeze mask, from the source's nearest points.
    base.freeze.clear();
    if (!source.freeze.empty()) {
        base.freeze.resize(base.vertexCount(), 0.0f);
        parallelFor(base.vertexCount(), 4096, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                const ClosestPoint nearest = closestPoint(sourceBvh, source, base.positions[v]);
                if (nearest.found) {
                    const Vec3 w = nearest.barycentric;
                    base.freeze[v] = snapFreeze(source.freeze[nearest.triangle[0]] * w.x +
                                                source.freeze[nearest.triangle[1]] * w.y +
                                                source.freeze[nearest.triangle[2]] * w.z);
                }
            }
        });
    }
    const uint64_t baseFaces = base.faceCount();
    MultiresMesh mesh(std::move(base));
    result.wantedLevels =
        settings.levels > 0
            ? settings.levels
            : automaticLevels(baseFaces,
                              settings.sourceQuads != 0 ? settings.sourceQuads : quadEquivalent(source),
                              settings.maxLevels);

    // Progress by vertices: each level has about four times the one below.
    double total = 0.0;
    for (uint32_t k = 1; k <= result.wantedLevels; ++k) {
        total += static_cast<double>(baseFaces) * static_cast<double>(1ull << (2 * k));
    }
    double done = 0.0;
    const bool budgeted = settings.budget.cpuBytes != 0 || settings.budget.gpuBytes != 0;
    for (uint32_t k = 1; k <= result.wantedLevels; ++k) {
        if (control.cancelled()) {
            result.cancelled = true;
            return result;
        }
        if (budgeted && !mesh.fitsBudget(settings.budget, nullptr, settings.heldElsewhere)) {
            result.limitedByMemory = true;
            break;
        }
        LevelBuild build = mesh.buildNextLevel(false);
        if (!build.level) {
            result.error = "level " + std::to_string(k) + " could not be built: " + build.error;
            return result;
        }
        MultiresLevel& level = *build.level;
        const std::size_t count = level.mesh->vertexCount();
        level.detail.resize(count);
        const float search = bake::bestGuessSearchDistance(boundsOf(level.smoothed), surface.bounds);
        std::atomic<uint64_t> fallbacks = 0;
        std::vector<Vec3>& positions = level.mesh->positions;
        parallelFor(count, 4096, [&](std::size_t begin, std::size_t end) {
            if (control.cancelled()) {
                return;
            }
            uint64_t missed = 0;
            for (std::size_t v = begin; v < end; ++v) {
                bake::TargetSample sample;
                sample.position = level.smoothed[v];
                sample.frame.normal = level.frames[v].normal;
                const bake::SourcePoint found =
                    bake::correspondByRay(surface, sample, search, bake::SampleChoice::Closest);
                Vec3 target = sample.position;
                if (found.hit) {
                    target = found.position;
                } else if (const ClosestPoint nearest = closestPoint(sourceBvh, source, sample.position);
                           nearest.found) {
                    target = nearest.point;
                    ++missed;
                }
                level.detail[v] = level.frames[v].toLocal(target - level.smoothed[v]);
                positions[v] = levelFinal(level, static_cast<uint32_t>(v));
            }
            fallbacks += missed;
        });
        if (control.cancelled()) {
            result.cancelled = true;
            return result;
        }
        result.samples += count;
        result.nearestFallbacks += fallbacks.load();
        mesh.commitLevel(std::move(level));
        std::string error;
        if (!mesh.updateThrough(k, &error)) {
            result.error = "level " + std::to_string(k) + " could not be rebuilt: " + error;
            return result;
        }
        result.levels = k;
        done += static_cast<double>(baseFaces) * static_cast<double>(1ull << (2 * k));
        control.report(total > 0.0 ? 0.95 * done / total : 0.95);
    }
    if (control.cancelled()) {
        result.cancelled = true;
        return result;
    }
    std::string error;
    if (!mesh.setActiveLevel(mesh.highestLevel(), &error)) {
        result.error = "the new mesh's top level could not be shown: " + error;
        return result;
    }
    control.report(1.0);
    result.mesh = std::move(mesh);
    result.ok = true;
    return result;
}

} // namespace cumadh::remesh
