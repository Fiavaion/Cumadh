#pragma once

// Helpers shared by the undo tests: a small multires mesh, random strokes recorded the
// way a brush records them, and bit-for-bit comparison of two meshes.

#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/undo/multires_access.h"
#include "core/undo/stroke_delta.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <random>
#include <span>
#include <vector>

namespace cumadh::undo_test {

// A 24-quad sphere with `levels` levels above its base, the highest active.
inline MultiresMesh makeMesh(int levels) {
    MultiresMesh mesh(makeQuadSphere(2));
    for (int i = 0; i < levels; ++i) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
    return mesh;
}

// Same bytes, so +0 / -0 and NaN payloads count as differences.
template <typename T>
bool sameBits(std::span<const T> a, std::span<const T> b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size_bytes()) == 0);
}
template <typename T>
bool sameBits(const std::vector<T>& a, const std::vector<T>& b) {
    return sameBits(std::span<const T>(a), std::span<const T>(b));
}

// Two layer stacks hold the same layers in the same order with the same ids, names,
// flags, opacities (bits) and offsets (bits of every vertex's value; how the offsets are
// stored may differ), and give the next layer the same id.
inline void requireSameLayers(const LayerStack& a, const LayerStack& b) {
    CHECK(a.nextId == b.nextId);
    REQUIRE(a.layers.size() == b.layers.size());
    for (std::size_t i = 0; i < a.layers.size(); ++i) {
        INFO("layer " << i);
        const SculptLayer& la = a.layers[i];
        const SculptLayer& lb = b.layers[i];
        CHECK(la.id == lb.id);
        CHECK(la.name == lb.name);
        CHECK(std::memcmp(&la.opacity, &lb.opacity, sizeof(float)) == 0);
        CHECK(la.visible == lb.visible);
        CHECK(la.locked == lb.locked);
        REQUIRE(la.offsets.vertexCount() == lb.offsets.vertexCount());
        std::vector<Vec3> va(la.offsets.vertexCount());
        std::vector<Vec3> vb(lb.offsets.vertexCount());
        for (uint32_t v = 0; v < va.size(); ++v) {
            va[v] = la.offsets.at(v);
            vb[v] = lb.offsets.at(v);
        }
        CHECK(sameBits(va, vb));
    }
}

// Two levels' freeze masks hold the same bits at every vertex (an empty mask reads as all
// zero: undo may leave a zero-filled one where there was none, which freezes nothing).
inline void requireSameFreeze(const Mesh& a, const Mesh& b) {
    REQUIRE(a.positions.size() == b.positions.size());
    std::vector<float> fa(a.positions.size());
    std::vector<float> fb(b.positions.size());
    for (uint32_t v = 0; v < fa.size(); ++v) {
        fa[v] = freezeAt(a, v);
        fb[v] = freezeAt(b, v);
    }
    CHECK(sameBits(fa, fb));
}

// Every stored array of every level, the active level and which levels are current,
// compared bit for bit as they are (stale levels included).
inline void requireSameRaw(const MultiresMesh& a, const MultiresMesh& b) {
    REQUIRE(a.levelCount() == b.levelCount());
    CHECK(a.activeLevel() == b.activeLevel());
    CHECK(MultiresUndoAccess::currentThrough(a) == MultiresUndoAccess::currentThrough(b));
    for (std::size_t k = 0; k < a.levelCount(); ++k) {
        INFO("level " << k);
        const MultiresLevel& la = a.levelData(k);
        const MultiresLevel& lb = b.levelData(k);
        CHECK(sameBits(la.mesh->positions, lb.mesh->positions));
        CHECK(sameBits(la.smoothed, lb.smoothed));
        CHECK(sameBits(la.frames, lb.frames));
        CHECK(sameBits(la.detail, lb.detail));
        requireSameLayers(la.layers, lb.layers);
        requireSameFreeze(*la.mesh, *lb.mesh);
        CHECK(la.mesh->corners == lb.mesh->corners);
        CHECK(la.mesh->faces == lb.mesh->faces);
    }
}

// The mesh as it is seen: the stored detail of every level as it is, and every level's
// positions, smoothed positions and frames once all levels are brought up to date (a
// stale level's arrays are placeholders until it is re-smoothed). Compared bit for bit.
inline void requireSameMesh(const MultiresMesh& a, const MultiresMesh& b) {
    REQUIRE(a.levelCount() == b.levelCount());
    for (std::size_t k = 0; k < a.levelCount(); ++k) {
        INFO("stored detail, level " << k);
        CHECK(sameBits(a.levelData(k).detail, b.levelData(k).detail));
        requireSameLayers(a.layers(k), b.layers(k));
        requireSameFreeze(a.level(k), b.level(k));
    }
    MultiresMesh ca = a;
    MultiresMesh cb = b;
    REQUIRE(ca.updateThrough(ca.highestLevel()));
    REQUIRE(cb.updateThrough(cb.highestLevel()));
    for (std::size_t k = 0; k < ca.levelCount(); ++k) {
        INFO("level " << k);
        CHECK(sameBits(ca.level(k).positions, cb.level(k).positions));
        CHECK(sameBits(ca.levelData(k).smoothed, cb.levelData(k).smoothed));
        CHECK(sameBits(ca.levelData(k).frames, cb.levelData(k).frames));
    }
}

// Distinct random vertices of level `level`.
inline std::vector<uint32_t> randomVertices(const MultiresMesh& mesh, std::size_t level, std::size_t count,
                                            std::mt19937& rng) {
    const auto vertexCount = static_cast<uint32_t>(mesh.level(level).positions.size());
    std::uniform_int_distribution<uint32_t> pick(0, vertexCount - 1);
    std::vector<uint32_t> vertices;
    std::vector<bool> used(vertexCount, false);
    while (vertices.size() < count && vertices.size() < vertexCount) {
        const uint32_t v = pick(rng);
        if (!used[v]) {
            used[v] = true;
            vertices.push_back(v);
        }
    }
    return vertices;
}

// One dab as a brush does it: record, then move the vertices by `offset`.
inline void dab(MultiresMesh& mesh, StrokeRecorder& recorder, std::size_t level,
                std::span<const uint32_t> vertices, Vec3 offset) {
    recorder.recordBefore(vertices);
    std::vector<Vec3> positions;
    for (const uint32_t v : vertices) {
        positions.push_back(mesh.level(level).positions[v] + offset);
    }
    REQUIRE(mesh.setPositions(level, vertices, positions));
}

// A stroke of `dabs` overlapping random dabs on the active level (dabs share vertices,
// so the recorder must keep each vertex's first value only).
inline std::unique_ptr<StrokeDelta> randomStroke(MultiresMesh& mesh, StrokeRecorder& recorder,
                                                 std::mt19937& rng, int dabs = 3) {
    const std::size_t level = mesh.activeLevel();
    REQUIRE(recorder.beginStroke(level));
    std::uniform_real_distribution<float> offset(-0.05f, 0.05f);
    const std::vector<uint32_t> pool = randomVertices(mesh, level, 24, rng);
    for (int d = 0; d < dabs; ++d) {
        std::vector<uint32_t> vertices;
        for (const uint32_t v : pool) {
            if (rng() % 2 == 0) {
                vertices.push_back(v);
            }
        }
        dab(mesh, recorder, level, vertices, Vec3{offset(rng), offset(rng), offset(rng)});
    }
    return recorder.endStroke();
}

} // namespace cumadh::undo_test
