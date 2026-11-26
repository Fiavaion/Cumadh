// Scene objects: unique names, appending meshes and combining objects into one.

#include "core/scene/scene.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <limits>
#include <string>
#include <unordered_set>
#include <vector>

using cumadh::Mesh;
using cumadh::Scene;
using cumadh::SceneObject;
using cumadh::Vec2;
using cumadh::Vec3;

namespace {

Mesh triangle(float x, bool withUvs) {
    Mesh mesh;
    mesh.positions = {{x, 0, 0}, {x + 1, 0, 0}, {x, 1, 0}};
    mesh.addFace({0, 1, 2});
    if (withUvs) {
        mesh.uvs = {{0.1f, 0.2f}, {0.3f, 0.4f}, {0.5f, 0.6f}};
    }
    return mesh;
}

Mesh quad(float x) {
    Mesh mesh;
    mesh.positions = {{x, 0, 0}, {x + 1, 0, 0}, {x + 1, 1, 0}, {x, 1, 0}};
    mesh.addFace({0, 1, 2, 3});
    return mesh;
}

} // namespace

TEST_CASE("Scene: unique object names", "[core][scene]") {
    cumadh::NameAllocator names;
    CHECK(names.allocate("Body") == "Body");
    CHECK(names.allocate("Body") == "Body_02");
    CHECK(names.allocate("Body") == "Body_03");
    // A name that already looks suffixed is only suffixed again if it is taken.
    CHECK(names.allocate("Body_02") == "Body_02_02");
    CHECK(names.allocate("Body_05") == "Body_05");
    CHECK(names.allocate("Body") == "Body_04");
    CHECK(names.allocate("Body") == "Body_06"); // Body_05 was taken by name
    CHECK(names.allocate("Head") == "Head");
    CHECK(names.allocate("") == "mesh");
    CHECK(names.allocate("") == "mesh_02");
    CHECK(names.allocate("mesh") == "mesh_03");
}

// User decision 2026-09-29: two-digit zero-padded suffixes up to 99, then plain numbers.
TEST_CASE("Scene: name suffixes are two digits up to 99, then grow", "[core][scene]") {
    cumadh::NameAllocator names;
    std::vector<std::string> given;
    for (int i = 0; i < 101; ++i) {
        given.push_back(names.allocate("Eye"));
    }
    CHECK(given[0] == "Eye");
    CHECK(given[1] == "Eye_02");
    CHECK(given[8] == "Eye_09");
    CHECK(given[9] == "Eye_10");
    CHECK(given[98] == "Eye_99");
    CHECK(given[99] == "Eye_100");
    CHECK(given[100] == "Eye_101");
}

// 4 000 nodes with one name took 66 s when every call scanned the objects for every
// suffix (O(n^3)); the bound is generous for a debug build on a slow CI runner.
TEST_CASE("Scene: 10 000 objects with one name are named quickly and uniquely", "[core][scene]") {
    constexpr int kCount = 10'000;
    const auto start = std::chrono::steady_clock::now();
    cumadh::NameAllocator names;
    std::vector<std::string> given;
    given.reserve(kCount);
    for (int i = 0; i < kCount; ++i) {
        given.push_back(names.allocate("Body"));
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    CHECK(seconds < 2.0);
    CHECK(given[0] == "Body");
    for (int i = 1; i < kCount; ++i) {
        const std::string number = std::to_string(i + 1);
        REQUIRE(given[static_cast<std::size_t>(i)] == (i + 1 < 10 ? "Body_0" : "Body_") + number);
    }
    CHECK(std::unordered_set<std::string>(given.begin(), given.end()).size() == kCount);
}

// The 32-bit index guard behind appendMesh and combineObjects. A mesh big enough to
// reach it would need 48 GiB of positions, so the check is tested on its own.
TEST_CASE("Scene: indexFit names the count that does not fit 32-bit indices", "[core][scene]") {
    constexpr std::size_t kMax = std::numeric_limits<uint32_t>::max();
    CHECK(cumadh::indexFit(0, 0) == cumadh::IndexFit::Fits);
    CHECK(cumadh::indexFit(kMax, kMax) == cumadh::IndexFit::Fits);
    CHECK(cumadh::indexFit(kMax + 1, 3) == cumadh::IndexFit::TooManyVertices);
    CHECK(cumadh::indexFit(3, kMax + 1) == cumadh::IndexFit::TooManyCorners);
    CHECK(cumadh::indexFit(kMax + 1, kMax + 1) == cumadh::IndexFit::TooManyVertices);
}

TEST_CASE("Scene: appendMesh renumbers vertices and corners", "[core][scene]") {
    Mesh target = quad(0);
    REQUIRE(cumadh::appendMesh(target, triangle(5, false)) == cumadh::IndexFit::Fits);
    CHECK(target.vertexCount() == 7);
    REQUIRE(target.faceCount() == 2);
    CHECK(target.faces[1] == cumadh::Face{4, 3});
    const auto second = target.faceVertices(1);
    CHECK(std::vector<uint32_t>(second.begin(), second.end()) == std::vector<uint32_t>{4, 5, 6});
    CHECK(target.positions[4] == Vec3{5, 0, 0});
    CHECK(target.uvs.empty()); // neither had UVs
}

TEST_CASE("Scene: appendMesh keeps per-corner UVs, padding meshes without them", "[core][scene]") {
    SECTION("UVs arrive after corners without them") {
        Mesh target = quad(0);
        REQUIRE(cumadh::appendMesh(target, triangle(5, true)) == cumadh::IndexFit::Fits);
        REQUIRE(target.uvs.size() == target.corners.size());
        CHECK(target.uvs[0] == Vec2{0, 0});
        CHECK(target.uvs[3] == Vec2{0, 0});
        CHECK(target.uvs[4] == Vec2{0.1f, 0.2f});
        CHECK(target.uvs[6] == Vec2{0.5f, 0.6f});
    }
    SECTION("a mesh without UVs after one with them") {
        Mesh target = triangle(0, true);
        REQUIRE(cumadh::appendMesh(target, quad(5)) == cumadh::IndexFit::Fits);
        REQUIRE(target.uvs.size() == target.corners.size());
        CHECK(target.uvs[2] == Vec2{0.5f, 0.6f});
        CHECK(target.uvs[3] == Vec2{0, 0});
        CHECK(target.uvs[6] == Vec2{0, 0});
    }
}

TEST_CASE("Scene: combineObjects merges every object into one, in order", "[core][scene]") {
    Scene scene;
    scene.objects.push_back({"Quad", quad(0), true});
    scene.objects.push_back({"Tri", triangle(5, true), false}); // hidden objects are merged too
    scene.objects.push_back({"Tri_2", triangle(9, false), true});

    REQUIRE(cumadh::combineObjects(scene, "model") == cumadh::IndexFit::Fits);
    REQUIRE(scene.objects.size() == 1);
    const SceneObject& combined = scene.objects[0];
    CHECK(combined.name == "model");
    CHECK(combined.visible);
    CHECK(combined.mesh.base().vertexCount() == 4 + 3 + 3);
    CHECK(combined.mesh.base().faceCount() == 3);
    CHECK(combined.mesh.base().corners.size() == 4 + 3 + 3);
    REQUIRE(combined.mesh.base().uvs.size() == combined.mesh.base().corners.size());
    CHECK(combined.mesh.base().uvs[4] == Vec2{0.1f, 0.2f});
    CHECK(combined.mesh.base().uvs[9] == Vec2{0, 0});
    const auto last = combined.mesh.base().faceVertices(2);
    CHECK(combined.mesh.base().positions[last[0]] == Vec3{9, 0, 0});
}

TEST_CASE("Scene: combineObjects on one object or none", "[core][scene]") {
    Scene empty;
    CHECK(cumadh::combineObjects(empty, "model") == cumadh::IndexFit::Fits);
    CHECK(empty.objects.empty());

    Scene single;
    single.objects.push_back({"Quad", quad(0), true});
    REQUIRE(cumadh::combineObjects(single, "model") == cumadh::IndexFit::Fits);
    REQUIRE(single.objects.size() == 1);
    CHECK(single.objects[0].name == "model");
    CHECK(single.objects[0].mesh.base().vertexCount() == 4);
}
