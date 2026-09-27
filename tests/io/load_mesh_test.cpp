#include "io/load_mesh.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <string_view>

using Catch::Matchers::ContainsSubstring;

namespace {

// One triangle in each format. The STL is ASCII; the readers' own tests cover binary.
constexpr std::string_view kObj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
constexpr std::string_view kPly = "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\n"
                                  "property float y\nproperty float z\nelement face 1\n"
                                  "property list uchar int vertex_indices\nend_header\n"
                                  "0 0 0\n1 0 0\n0 1 0\n3 0 1 2\n";
constexpr std::string_view kStl = "solid t\nfacet normal 0 0 1\nouter loop\n"
                                  "vertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\n"
                                  "endloop\nendfacet\nendsolid t\n";
constexpr std::string_view kFbx = "; FBX 7.4.0 project file\n"
                                  "Objects:  {\n"
                                  "\tGeometry: 1, \"Geometry::T\", \"Mesh\" {\n"
                                  "\t\tVertices: *9 {\n\t\t\ta: 0,0,0,1,0,0,0,1,0\n\t\t}\n"
                                  "\t\tPolygonVertexIndex: *3 {\n\t\t\ta: 0,1,-3\n\t\t}\n"
                                  "\t}\n"
                                  "\tModel: 2, \"Model::T\", \"Mesh\" {\n\t}\n"
                                  "}\n"
                                  "Connections:  {\n\tC: \"OO\",2,0\n\tC: \"OO\",1,2\n}\n";

void checkTriangleLoads(std::string_view extension, std::string_view contents) {
    INFO("extension " << extension);
    const cre::test::TempFile file("cre_load_mesh", extension);
    REQUIRE(cre::test::writeFile(file.path(), contents));
    const auto result = cre::io::loadMesh(file.path());
    REQUIRE(result.ok());
    CHECK(result.mesh.vertexCount() == 3);
    CHECK(result.mesh.faceCount() == 1);
}

} // namespace

TEST_CASE("loadMesh: dispatches on the extension, ignoring case", "[io][load_mesh]") {
    checkTriangleLoads(".obj", kObj);
    checkTriangleLoads(".OBJ", kObj);
    checkTriangleLoads(".ply", kPly);
    checkTriangleLoads(".Ply", kPly);
    checkTriangleLoads(".stl", kStl);
    checkTriangleLoads(".STL", kStl);
    checkTriangleLoads(".fbx", kFbx);
    checkTriangleLoads(".FBX", kFbx);
}

TEST_CASE("loadMesh: unknown extensions and reader errors are reported", "[io][load_mesh]") {
    const cre::test::TempFile unknown("cre_load_mesh", ".xyz");
    REQUIRE(cre::test::writeFile(unknown.path(), kObj));
    CHECK_THAT(cre::io::loadMesh(unknown.path()).error,
               ContainsSubstring("unsupported mesh file type '.xyz'") && ContainsSubstring("cre_load_mesh"));
    CHECK_THAT(cre::io::loadMesh("no_extension").error, ContainsSubstring("unsupported mesh file type ''"));

    // The right reader runs: PLY text in a .stl file is not an STL.
    const cre::test::TempFile wrong("cre_load_mesh", ".stl");
    REQUIRE(cre::test::writeFile(wrong.path(), kPly));
    CHECK_FALSE(cre::io::loadMesh(wrong.path()).ok());

    CHECK_THAT(cre::io::loadMesh(unknown.path().parent_path() / "cre_no_such_mesh_9e2b.fbx").error,
               ContainsSubstring("cre_no_such_mesh_9e2b.fbx"));
}

TEST_CASE("loadMesh: lists the extensions it supports", "[io][load_mesh]") {
    const auto extensions = cre::io::supportedMeshExtensions();
    REQUIRE(extensions.size() == 4);
    CHECK(extensions[0] == ".obj");
    CHECK(extensions[3] == ".fbx");
}
