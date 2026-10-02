// Tangents for tangent-space normal maps (core/mesh/tangents.h, ADR-018).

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

using Catch::Matchers::WithinAbs;
using cre::Mesh;
using cre::Vec2;
using cre::Vec3;
using cre::Vec4;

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
    return cre::BasicTangentGenerator().cornerTangents(mesh, cre::computeVertexNormals(mesh));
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
    Mesh sphere = cre::makeQuadSphere(6);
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
    const std::vector<Vec3> normals = cre::computeVertexNormals(sphere);
    const std::vector<Vec4> tangents = cre::BasicTangentGenerator().cornerTangents(sphere, normals);
    REQUIRE(tangents.size() == sphere.corners.size());
    for (std::size_t c = 0; c < tangents.size(); ++c) {
        const Vec3 t{tangents[c].x, tangents[c].y, tangents[c].z};
        const Vec3 n = normals[sphere.corners[c]];
        CHECK_THAT(cre::length(t), WithinAbs(1.0f, 1e-5f));
        CHECK_THAT(cre::dot(t, n), WithinAbs(0.0f, 1e-5f));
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
    struct Fixed final : cre::TangentGenerator {
        std::vector<Vec4> cornerTangents(const Mesh& mesh, std::span<const Vec3>) const override {
            return std::vector<Vec4>(mesh.corners.size(), Vec4{0.0f, 1.0f, 0.0f, -1.0f});
        }
    };
    CHECK(dynamic_cast<const cre::BasicTangentGenerator*>(cre::tangentGenerator().get()) != nullptr);
    auto fixed = std::make_shared<Fixed>();
    cre::setTangentGenerator(fixed);
    CHECK(cre::tangentGenerator() == fixed);
    cre::setTangentGenerator(nullptr);
    CHECK(dynamic_cast<const cre::BasicTangentGenerator*>(cre::tangentGenerator().get()) != nullptr);
}
