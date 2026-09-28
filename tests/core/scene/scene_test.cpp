// Scene objects: unique names, appending meshes and combining objects into one.

#include "core/scene/scene.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using cre::Mesh;
using cre::Scene;
using cre::SceneObject;
using cre::Vec2;
using cre::Vec3;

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
    std::vector<SceneObject> objects;
    CHECK(cre::uniqueObjectName(objects, "Body") == "Body");
    objects.push_back({"Body", {}, true});
    CHECK(cre::uniqueObjectName(objects, "Body") == "Body_2");
    objects.push_back({"Body_2", {}, true});
    CHECK(cre::uniqueObjectName(objects, "Body") == "Body_3");
    // A name that already looks suffixed is only suffixed again if it is taken.
    CHECK(cre::uniqueObjectName(objects, "Body_2") == "Body_2_2");
    CHECK(cre::uniqueObjectName(objects, "Head") == "Head");
    CHECK(cre::uniqueObjectName(objects, "") == "mesh");
}

TEST_CASE("Scene: appendMesh renumbers vertices and corners", "[core][scene]") {
    Mesh target = quad(0);
    REQUIRE(cre::appendMesh(target, triangle(5, false)));
    CHECK(target.vertexCount() == 7);
    REQUIRE(target.faceCount() == 2);
    CHECK(target.faces[1] == cre::Face{4, 3});
    const auto second = target.faceVertices(1);
    CHECK(std::vector<uint32_t>(second.begin(), second.end()) == std::vector<uint32_t>{4, 5, 6});
    CHECK(target.positions[4] == Vec3{5, 0, 0});
    CHECK(target.uvs.empty()); // neither had UVs
}

TEST_CASE("Scene: appendMesh keeps per-corner UVs, padding meshes without them", "[core][scene]") {
    SECTION("UVs arrive after corners without them") {
        Mesh target = quad(0);
        REQUIRE(cre::appendMesh(target, triangle(5, true)));
        REQUIRE(target.uvs.size() == target.corners.size());
        CHECK(target.uvs[0] == Vec2{0, 0});
        CHECK(target.uvs[3] == Vec2{0, 0});
        CHECK(target.uvs[4] == Vec2{0.1f, 0.2f});
        CHECK(target.uvs[6] == Vec2{0.5f, 0.6f});
    }
    SECTION("a mesh without UVs after one with them") {
        Mesh target = triangle(0, true);
        REQUIRE(cre::appendMesh(target, quad(5)));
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

    REQUIRE(cre::combineObjects(scene, "model"));
    REQUIRE(scene.objects.size() == 1);
    const SceneObject& combined = scene.objects[0];
    CHECK(combined.name == "model");
    CHECK(combined.visible);
    CHECK(combined.mesh.vertexCount() == 4 + 3 + 3);
    CHECK(combined.mesh.faceCount() == 3);
    CHECK(combined.mesh.corners.size() == 4 + 3 + 3);
    REQUIRE(combined.mesh.uvs.size() == combined.mesh.corners.size());
    CHECK(combined.mesh.uvs[4] == Vec2{0.1f, 0.2f});
    CHECK(combined.mesh.uvs[9] == Vec2{0, 0});
    const auto last = combined.mesh.faceVertices(2);
    CHECK(combined.mesh.positions[last[0]] == Vec3{9, 0, 0});
}

TEST_CASE("Scene: combineObjects on one object or none", "[core][scene]") {
    Scene empty;
    CHECK(cre::combineObjects(empty, "model"));
    CHECK(empty.objects.empty());

    Scene single;
    single.objects.push_back({"Quad", quad(0), true});
    REQUIRE(cre::combineObjects(single, "model"));
    REQUIRE(single.objects.size() == 1);
    CHECK(single.objects[0].name == "model");
    CHECK(single.objects[0].mesh.vertexCount() == 4);
}
