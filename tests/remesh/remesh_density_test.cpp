// Adaptive density from curvature and thinness (src/remesh/remesh_density.h; remesh rework R4,
// docs/design/remesh-rework.md F2; ADR-024 amendment "Density"): a thin wall measures its
// thickness and asks for smaller quads than a thick part of the same shape, within the cap.

#include "core/mesh/normals.h"
#include "remesh/remesh_density.h"
#include "remesh_test_meshes.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

// The cube [-1, 1]^3 and, beside it, the same cube flattened to a plate `thickness` thick: one
// mesh of two pieces. Vertices [0, cubeVertices) are the cube's.
Mesh cubeAndPlate(float thickness, uint32_t& cubeVertices) {
    Mesh mesh = remesh_test::makeBoxMesh(16);
    cubeVertices = mesh.vertexCount();
    const Mesh plate = remesh_test::makeBoxMesh(16);
    for (const Vec3 p : plate.positions) {
        mesh.positions.push_back({p.x + 4.0f, p.y, p.z * 0.5f * thickness});
    }
    for (uint32_t f = 0; f < plate.faceCount(); ++f) {
        const std::span<const uint32_t> v = plate.faceVertices(f);
        mesh.addFace({v[0] + cubeVertices, v[1] + cubeVertices, v[2] + cubeVertices});
    }
    return mesh;
}

// Whether vertex `p` of the plate lies in the middle of one of its two large faces.
bool midPlate(Vec3 p) { return p.x > 3.5f && p.x < 4.5f && std::fabs(p.y) < 0.5f; }
// Whether vertex `p` of the cube lies in the middle of its +z face.
bool midCubeFace(Vec3 p) { return std::fabs(p.x) < 0.5f && std::fabs(p.y) < 0.5f && p.z > 0.9f; }

} // namespace

TEST_CASE("The thickness of a thin plate is measured through it", "[remesh]") {
    uint32_t cubeVertices = 0;
    const Mesh mesh = cubeAndPlate(0.1f, cubeVertices);
    const std::vector<float> thickness = surfaceThickness(mesh, 1.0f);
    for (uint32_t v = cubeVertices; v < mesh.vertexCount(); ++v) {
        if (midPlate(mesh.positions[v])) {
            INFO("vertex " << v);
            CHECK(std::fabs(thickness[v] - 0.1f) < 0.02f);
        }
    }
    // The cube is two units through: farther than the reach.
    for (uint32_t v = 0; v < cubeVertices; ++v) {
        if (midCubeFace(mesh.positions[v])) {
            CHECK(thickness[v] == 1.0f);
        }
    }
}

TEST_CASE("Adaptive density asks for smaller quads on a thin plate, within the cap", "[remesh]") {
    uint32_t cubeVertices = 0;
    const Mesh mesh = cubeAndPlate(0.05f, cubeVertices);
    // About 0.2-unit quads: the plate is a quarter of a quad thick.
    const std::vector<float> density = adaptiveDensity(mesh, 400);
    REQUIRE(density.size() == mesh.vertexCount());
    double plate = 0.0;
    double cube = 0.0;
    int plateCount = 0;
    int cubeCount = 0;
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        if (v >= cubeVertices && midPlate(mesh.positions[v])) {
            plate += density[v];
            ++plateCount;
        } else if (v < cubeVertices && midCubeFace(mesh.positions[v])) {
            cube += density[v];
            ++cubeCount;
        }
    }
    REQUIRE(plateCount > 0);
    REQUIRE(cubeCount > 0);
    plate /= plateCount;
    cube /= cubeCount;
    INFO("mean density mid plate " << plate << ", mid cube face " << cube);
    CHECK(plate > 3.0 * cube);
    // The cap: no vertex asks for more than kMaxDensityRatio times the area-weighted mean.
    std::vector<double> area(mesh.vertexCount(), 0.0);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        for (const uint32_t v : mesh.faceVertices(f)) {
            area[v] += static_cast<double>(length(polygonNormalTimesTwoArea(mesh, f))) / 6.0;
        }
    }
    double total = 0.0;
    double weighted = 0.0;
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        total += area[v];
        weighted += area[v] * density[v];
        CHECK(density[v] >= 1.0f);
    }
    CHECK(*std::max_element(density.begin(), density.end()) <= kMaxDensityRatio * weighted / total * 1.0001);
}
