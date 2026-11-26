// The tangent space of baked maps (src/bake/tangent_space.h): MikkTSpace on the target's
// UVs, the reference's encode/decode pair and the green channel conventions.

#include "bake/tangent_space.h"
#include "bake/target_surface.h"
#include "bake_test_meshes.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>

using namespace cumadh;
using namespace cumadh::bake;

namespace {

bool nearlyEqual(Vec3 a, Vec3 b, float tolerance = 1e-5f) { return length(a - b) <= tolerance; }

} // namespace

TEST_CASE("MikkTSpace tangents follow +u with a positive sign on an unmirrored plane", "[bake][tangent]") {
    const Mesh plane = testing::uvPlane(2, 1.0f);
    TargetSurface surface;
    std::string error;
    REQUIRE(buildTargetSurface(plane, 0, true, surface, error));
    for (std::size_t i = 0; i < surface.tangents.tangents.size(); ++i) {
        CHECK(nearlyEqual(surface.tangents.tangents[i], {1, 0, 0}));
        CHECK(surface.tangents.signs[i] == 1.0f);
    }
}

TEST_CASE("MikkTSpace tangents and signs follow mirrored and rotated UVs", "[bake][tangent]") {
    Mesh plane = testing::uvPlane(2, 1.0f);
    SECTION("u mirrored: tangent -X and sign -1 so the bitangent stays +v (+Y)") {
        for (Vec2& uv : plane.uvs) {
            uv.x = 1.0f - uv.x;
        }
        TargetSurface surface;
        std::string error;
        REQUIRE(buildTargetSurface(plane, 0, true, surface, error));
        for (std::size_t i = 0; i < surface.tangents.tangents.size(); ++i) {
            CHECK(nearlyEqual(surface.tangents.tangents[i], {-1, 0, 0}));
            CHECK(surface.tangents.signs[i] == -1.0f);
            const InterpolatedFrame frame{{0, 0, 1}, surface.tangents.tangents[i], surface.tangents.signs[i]};
            CHECK(nearlyEqual(frame.bitangent(), {0, 1, 0}));
        }
    }
    SECTION("UVs turned 90 degrees: u along +Y") {
        for (Vec2& uv : plane.uvs) {
            uv = {uv.y, 1.0f - uv.x};
        }
        TargetSurface surface;
        std::string error;
        REQUIRE(buildTargetSurface(plane, 0, true, surface, error));
        for (std::size_t i = 0; i < surface.tangents.tangents.size(); ++i) {
            CHECK(nearlyEqual(surface.tangents.tangents[i], {0, 1, 0}));
            CHECK(surface.tangents.signs[i] == 1.0f);
        }
    }
}

TEST_CASE("MikkTSpace tangents are unit and orthogonal to the vertex normal on a sphere", "[bake][tangent]") {
    const Mesh sphere = testing::uvQuadSphere(4);
    TargetSurface surface;
    std::string error;
    REQUIRE(buildTargetSurface(sphere, 1, true, surface, error));
    std::size_t bad = 0;
    for (uint32_t t = 0; t < surface.triangles.count(); ++t) {
        for (int i = 0; i < 3; ++i) {
            const Vec3 tangent = surface.tangents.tangents[std::size_t{t} * 3 + i];
            const Vec3 n =
                surface.normals[surface.mesh.corners[surface.triangles.corners[std::size_t{t} * 3 + i]]];
            if (std::fabs(length(tangent) - 1.0f) > 1e-4f || std::fabs(dot(tangent, n)) > 1e-4f) {
                ++bad;
            }
        }
    }
    CHECK(bad == 0);
}

TEST_CASE("Tangent normal encoding is the exact inverse of the renderer's decoding", "[bake][tangent]") {
    // Unnormalised, slightly skewed frames, as interpolation gives.
    const InterpolatedFrame frames[] = {
        {{0, 0, 1}, {1, 0, 0}, 1.0f},
        {{0.1f, 0.05f, 0.98f}, {0.97f, 0.02f, -0.12f}, 1.0f},
        {{0.1f, 0.05f, 0.98f}, {0.97f, 0.02f, -0.12f}, -1.0f},
        {{-0.6f, 0.7f, 0.3f}, {0.2f, 0.5f, -0.8f}, 1.0f},
    };
    const Vec3 tangentNormals[] = {
        {0, 0, 1}, normalize(Vec3{0.3f, -0.2f, 0.9f}), normalize(Vec3{-0.5f, 0.4f, 0.7f})};
    for (const InterpolatedFrame& frame : frames) {
        for (const Vec3 t : tangentNormals) {
            CHECK(nearlyEqual(encodeTangentNormal(frame, decodeTangentNormal(frame, t)), t, 1e-5f));
        }
        // The surface's own normal is "flat" (0, 0, 1) in tangent space.
        CHECK(nearlyEqual(encodeTangentNormal(frame, normalize(frame.normal)), {0, 0, 1}, 1e-2f));
    }
}

TEST_CASE("Green grows towards +v in OpenGL maps and towards -v in DirectX maps", "[bake][tangent]") {
    // A plane with u along +X and v along +Y; a normal tilted towards +Y (+v).
    const InterpolatedFrame frame{{0, 0, 1}, {1, 0, 0}, 1.0f};
    const Vec3 tilted = normalize(Vec3{0.0f, 0.5f, 1.0f});
    const Vec3 t = encodeTangentNormal(frame, tilted);
    CHECK(t.y > 0.4f);
    CHECK(normalToColour(t, GreenChannel::OpenGL).y > 0.7f);
    CHECK(normalToColour(t, GreenChannel::DirectX).y < 0.3f);
    CHECK(std::fabs(normalToColour(t, GreenChannel::OpenGL).x - 0.5f) < 1e-6f);
    // Mirrored UVs (sign -1, tangent -X): +v is still +Y, so green still grows.
    const InterpolatedFrame mirrored{{0, 0, 1}, {-1, 0, 0}, -1.0f};
    CHECK(encodeTangentNormal(mirrored, tilted).y > 0.4f);
}

TEST_CASE("Vertex normals are weighted by corner angle as Blender weights them", "[bake][tangent]") {
    // Vertex 0 has a 90-degree corner in a face in z = 0 and a 45-degree corner in a face
    // in the x = 0 plane: angle weighting gives the first face twice the weight.
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 1, 1}};
    mesh.addFace({0, 1, 2}); // normal +Z, 90 degrees at vertex 0
    mesh.addFace({0, 3, 2}); // in x = 0, normal -X, 45 degrees at vertex 0
    const std::vector<Vec3> normals = angleWeightedNormals(mesh);
    const Vec3 first{0, 0, 1};
    const Vec3 second =
        normalize(cross(mesh.positions[3] - mesh.positions[0], mesh.positions[2] - mesh.positions[0]));
    const Vec3 expected = normalize(first * 1.5707963f + second * 0.7853982f);
    CHECK(nearlyEqual(normals[0], expected, 1e-5f));
}
