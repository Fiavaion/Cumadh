#pragma once

// Helpers for the brush, stroke engine and stroke worker tests: the golden sphere, a
// camera looking at it, and synthetic strokes.

#include "core/input/pointer_sample.h"
#include "core/math/vec.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/camera.h"
#include "io/obj.h"
#include "sculpt/stroke_fixture.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace cumadh::sculpt::test {

inline std::filesystem::path repoRoot() {
    return std::filesystem::path(CUMADH_GOLDEN_DIR).parent_path().parent_path();
}

// tests/data/quad_sphere.obj (1536 quads, radius 1) with `levels` levels, the highest
// active: the "fixed sphere" of PRD M2's golden brush tests.
inline MultiresMesh goldenSphere(uint32_t levels) {
    const io::ObjReadResult read = io::loadObjFile(repoRoot() / "tests" / "data" / "quad_sphere.obj");
    INFO(read.error);
    REQUIRE(read.error.empty());
    MultiresMesh mesh(read.mesh);
    for (uint32_t k = 0; k < levels; ++k) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
    return mesh;
}

// A camera 3.2 units from the origin, turned a little so the sphere is seen off-axis.
inline Camera sphereCamera() {
    Camera camera;
    camera.focus = Vec3{0.0f, 0.0f, 0.0f};
    camera.pivot = camera.focus;
    camera.distance = 3.2f;
    camera.yaw = 0.35f;
    camera.pitch = -0.3f;
    camera.nearClip = 0.01f;
    camera.farClip = 100.0f;
    return camera;
}

inline constexpr Vec2 kViewport{800.0f, 600.0f};

inline input::PointerSample penAt(double time, Vec2 position, float pressure) {
    input::PointerSample sample;
    sample.timeSeconds = time;
    sample.position = position;
    sample.pressure = pressure;
    sample.kind = input::PointerKind::Pen;
    sample.device = input::PointerDevice::Stylus;
    sample.phase = input::PointerPhase::Move;
    sample.buttons = 1;
    return sample;
}

// `count` samples along a quadratic curve from `from` through `via` to `to`, 5 ms apart,
// with pressure rising from 0.4 to 1 and falling back to 0.7 (a pen stroke's shape).
inline std::vector<input::PointerSample> curvedStroke(Vec2 from, Vec2 via, Vec2 to, int count) {
    std::vector<input::PointerSample> samples;
    for (int i = 0; i < count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1);
        const Vec2 a = from + (via - from) * t;
        const Vec2 b = via + (to - via) * t;
        const float pressure = t < 0.5f ? 0.4f + 1.2f * t : 1.0f - 0.6f * (t - 0.5f);
        samples.push_back(penAt(0.005 * i, a + (b - a) * t, pressure));
    }
    return samples;
}

// A random curved stroke across the middle of the viewport.
inline std::vector<input::PointerSample> randomStroke(std::mt19937& rng, int count) {
    std::uniform_real_distribution<float> x(250.0f, 550.0f);
    std::uniform_real_distribution<float> y(170.0f, 430.0f);
    return curvedStroke(Vec2{x(rng), y(rng)}, Vec2{x(rng), y(rng)}, Vec2{x(rng), y(rng)}, count);
}

inline std::string readText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

} // namespace cumadh::sculpt::test
