// The viewport's tangents (core/mesh/tangents.h, ADR-018): the bake's MikkTSpace
// (bake::MikkTangentGenerator), and the normals both use.

#include "bake/tangent_space.h"
#include "bake/target_surface.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"
#include "core/mesh/primitives.h"
#include "core/mesh/tangents.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

using Catch::Matchers::WithinAbs;
using cumadh::Mesh;
using cumadh::Vec2;
using cumadh::Vec3;
using cumadh::Vec4;

namespace {

// A unit quad in the XY plane facing +Z, its UVs the XY coordinates (optionally mirrored
// in U), split into `n` x `n` quads.
Mesh planeGrid(int n, bool mirrorU) {
    Mesh mesh;
    for (int y = 0; y <= n; ++y) {
        for (int x = 0; x <= n; ++x) {
            mesh.positions.push_back({static_cast<float>(x) / n, static_cast<float>(y) / n, 0.0f});
        }
    }
    const auto at = [n](int x, int y) { return static_cast<uint32_t>(y * (n + 1) + x); };
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const uint32_t quad[4] = {at(x, y), at(x + 1, y), at(x + 1, y + 1), at(x, y + 1)};
            mesh.addFace(quad);
            for (const uint32_t v : quad) {
                const Vec3 p = mesh.positions[v];
                mesh.uvs.push_back({mirrorU ? -p.x : p.x, p.y});
            }
        }
    }
    return mesh;
}

std::vector<Vec4> tangentsOf(const Mesh& mesh) {
    return cumadh::bake::MikkTangentGenerator().cornerTangents(mesh, cumadh::computeVertexNormals(mesh));
}

} // namespace

TEST_CASE("Tangents: a plane with aligned UVs has tangent +X and handedness +1", "[tangents]") {
    const Mesh mesh = planeGrid(3, false);
    const std::vector<Vec4> tangents = tangentsOf(mesh);
    REQUIRE(tangents.size() == mesh.corners.size());
    for (const Vec4& t : tangents) {
        CHECK_THAT(t.x, WithinAbs(1.0f, 1e-6f));
        CHECK_THAT(t.y, WithinAbs(0.0f, 1e-6f));
        CHECK_THAT(t.z, WithinAbs(0.0f, 1e-6f));
        CHECK(t.w == 1.0f);
    }
}

TEST_CASE("Tangents: mirrored UVs turn the tangent and the handedness", "[tangents]") {
    const Mesh mesh = planeGrid(2, true);
    for (const Vec4& t : tangentsOf(mesh)) {
        // U grows towards -X; B = w cross(N, T) = -cross(Z, -X) = +Y, still the direction of +V.
        CHECK_THAT(t.x, WithinAbs(-1.0f, 1e-6f));
        CHECK(t.w == -1.0f);
    }
}

TEST_CASE("Tangents: on a sphere they are unit and orthogonal to the normals", "[tangents]") {
    Mesh sphere = cumadh::makeQuadSphere(6);
    // Longitude/latitude UVs per corner, with a seam where the longitude wraps.
    for (uint32_t f = 0; f < sphere.faceCount(); ++f) {
        float longitudes[4] = {};
        const auto vertices = sphere.faceVertices(f);
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const Vec3 p = sphere.positions[vertices[i]];
            longitudes[i] = std::atan2(p.x, p.z) / (2.0f * std::numbers::pi_v<float>)+0.5f;
        }
        const float first = longitudes[0];
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            float u = longitudes[i];
            u += u - first > 0.5f ? -1.0f : first - u > 0.5f ? 1.0f : 0.0f; // the face stays on one side
            const Vec3 p = sphere.positions[vertices[i]];
            sphere.uvs.push_back({u, std::acos(std::clamp(p.y, -1.0f, 1.0f)) / std::numbers::pi_v<float>});
        }
    }
    const std::vector<Vec3> normals = cumadh::computeVertexNormals(sphere);
    const std::vector<Vec4> tangents = cumadh::bake::MikkTangentGenerator().cornerTangents(sphere, normals);
    REQUIRE(tangents.size() == sphere.corners.size());
    for (std::size_t c = 0; c < tangents.size(); ++c) {
        const Vec3 t{tangents[c].x, tangents[c].y, tangents[c].z};
        const Vec3 n = normals[sphere.corners[c]];
        CHECK_THAT(cumadh::length(t), WithinAbs(1.0f, 1e-5f));
        CHECK_THAT(cumadh::dot(t, n), WithinAbs(0.0f, 1e-5f));
        CHECK(std::abs(tangents[c].w) == 1.0f);
    }
}

TEST_CASE("Tangents: corners of a vertex with one UV share their tangent", "[tangents]") {
    const Mesh mesh = planeGrid(3, false);
    const std::vector<Vec4> tangents = tangentsOf(mesh);
    for (std::size_t a = 0; a < mesh.corners.size(); ++a) {
        for (std::size_t b = a + 1; b < mesh.corners.size(); ++b) {
            if (mesh.corners[a] == mesh.corners[b]) {
                CHECK(tangents[a] == tangents[b]);
            }
        }
    }
}

TEST_CASE("Tangents: no UVs gives no tangents", "[tangents]") {
    Mesh mesh = planeGrid(1, false);
    mesh.uvs.clear();
    CHECK(tangentsOf(mesh).empty());
}

TEST_CASE("Tangents: the registered generator is used until it is replaced", "[tangents]") {
    struct Fixed final : cumadh::TangentGenerator {
        std::vector<Vec4> cornerTangents(const Mesh& mesh, std::span<const Vec3>) const override {
            return std::vector<Vec4>(mesh.corners.size(), Vec4{0.0f, 1.0f, 0.0f, -1.0f});
        }
    };
    CHECK(cumadh::tangentGenerator() == nullptr); // no built-in one: the app registers MikkTSpace
    auto fixed = std::make_shared<Fixed>();
    cumadh::setTangentGenerator(fixed);
    CHECK(cumadh::tangentGenerator() == fixed);
    cumadh::setTangentGenerator(nullptr);
    CHECK(cumadh::tangentGenerator() == nullptr);
}

TEST_CASE("Tangents: each corner has the bake's MikkTSpace frame", "[tangents][bake]") {
    // The viewport's tangents are the bake's (ADR-018): for every triangle corner the
    // bake computes, the generator gives its mesh corner the same tangent and sign, bit
    // for bit. Mutant: the generator keeps the last triangle corner of a mesh corner
    // instead of the first, or recomputes tangents its own way.
    Mesh sphere = cumadh::makeQuadSphere(4);
    for (uint32_t f = 0; f < sphere.faceCount(); ++f) {
        for (const uint32_t v : sphere.faceVertices(f)) {
            const Vec3 p = sphere.positions[v];
            sphere.uvs.push_back({0.5f + 0.4f * p.x + 0.05f * p.z * p.z, 0.5f + 0.4f * p.y});
        }
    }
    const std::vector<Vec3> normals = cumadh::computeVertexNormals(sphere);
    const std::vector<Vec4> viewport = cumadh::bake::MikkTangentGenerator().cornerTangents(sphere, normals);
    const cumadh::bake::FanTriangles triangles = cumadh::bake::fanTriangles(sphere);
    cumadh::bake::CornerTangents baked;
    std::string error;
    REQUIRE(cumadh::bake::computeMikkTangents(sphere, normals, triangles, baked, error));
    REQUIRE(viewport.size() == sphere.corners.size());
    for (std::size_t i = 0; i < triangles.corners.size(); ++i) {
        const Vec4 t = viewport[triangles.corners[i]];
        CHECK(Vec3{t.x, t.y, t.z} == baked.tangents[i]);
        CHECK(t.w == baked.signs[i]);
    }
}

TEST_CASE("Normals: the viewport and the bake weigh faces by their angle", "[normals][bake]") {
    // One definition (core/mesh/normals.h): the viewport's normals, the bake's target
    // surface normals and MikkTSpace's input are the same bits, so a baked normal map
    // previews as baked. A fan of one large and two small triangles around vertex 0
    // tells angle weighting from area weighting.
    Mesh fan;
    fan.positions = {{0.0f, 0.0f, 0.0f},
                     {4.0f, 0.0f, 0.0f},
                     {0.0f, 4.0f, 1.0f},
                     {-0.3f, 0.3f, 0.6f},
                     {-0.3f, -0.3f, 0.2f}};
    fan.addFace({0, 1, 2});
    fan.addFace({0, 2, 3});
    fan.addFace({0, 3, 4});
    for (std::size_t c = 0; c < fan.corners.size(); ++c) {
        const Vec3 p = fan.positions[fan.corners[c]];
        fan.uvs.push_back({p.x * 0.1f + 0.5f, p.y * 0.1f + 0.5f});
    }
    const std::vector<Vec3> display = cumadh::computeVertexNormals(fan);
    CHECK(display == cumadh::bake::angleWeightedNormals(fan));
    cumadh::bake::TargetSurface target;
    std::string error;
    REQUIRE(cumadh::bake::buildTargetSurface(fan, 0, true, target, error));
    REQUIRE(target.normals.size() == display.size());
    CHECK(target.normals == display);

    // By hand: each face's unit normal times its angle at vertex 0.
    Vec3 expected;
    for (uint32_t f = 0; f < fan.faceCount(); ++f) {
        const auto v = fan.faceVertices(f);
        const Vec3 a = cumadh::normalize(fan.positions[v[1]] - fan.positions[v[0]]);
        const Vec3 b = cumadh::normalize(fan.positions[v[2]] - fan.positions[v[0]]);
        const Vec3 unit = cumadh::normalize(cumadh::cross(fan.positions[v[1]] - fan.positions[v[0]],
                                                          fan.positions[v[2]] - fan.positions[v[0]]));
        expected += unit * std::acos(std::clamp(cumadh::dot(a, b), -1.0f, 1.0f));
    }
    expected = cumadh::normalize(expected);
    CHECK_THAT(display[0].x, WithinAbs(expected.x, 1e-6f));
    CHECK_THAT(display[0].y, WithinAbs(expected.y, 1e-6f));
    CHECK_THAT(display[0].z, WithinAbs(expected.z, 1e-6f));
    // Area weighting (the old display normals) points elsewhere: the large face dominates.
    Vec3 area;
    for (uint32_t f = 0; f < fan.faceCount(); ++f) {
        area += cumadh::polygonNormalTimesTwoArea(fan, f);
    }
    CHECK(cumadh::dot(cumadh::normalize(area), display[0]) < 0.99f);
}
