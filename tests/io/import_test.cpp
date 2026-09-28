// Import dispatch by file extension.

#include "io/import.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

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

void checkTriangleImports(std::string_view extension, std::string_view contents) {
    INFO("extension " << extension);
    const cre::test::TempFile file("cre_import", extension);
    REQUIRE(cre::test::writeFile(file.path(), contents));
    const cre::io::MeshReadResult result = cre::io::importMesh(file.path());
    REQUIRE(result.ok());
    CHECK(result.mesh.vertexCount() == 3);
    CHECK(result.mesh.faceCount() == 1);
}

} // namespace

TEST_CASE("Import: every format is listed and found case-insensitively", "[io][import]") {
    const auto formats = cre::io::importFormats();
    REQUIRE(formats.size() == 4);
    CHECK(formats[0].extension == ".obj");

    for (const std::string_view name : {"model.OBJ", "model.Fbx", "model.ply", "model.STL"}) {
        INFO(name);
        CHECK(cre::io::findImportFormat(name) != nullptr);
    }
    CHECK(cre::io::findImportFormat("model.obj.bak") == nullptr);
    CHECK(cre::io::findImportFormat("no_extension") == nullptr);
}

TEST_CASE("Import: each format is read through the dispatch", "[io][import]") {
    checkTriangleImports(".obj", kObj);
    checkTriangleImports(".OBJ", kObj);
    checkTriangleImports(".ply", kPly);
    checkTriangleImports(".Ply", kPly);
    checkTriangleImports(".stl", kStl);
    checkTriangleImports(".STL", kStl);
    checkTriangleImports(".fbx", kFbx);
    checkTriangleImports(".FBX", kFbx);
}

TEST_CASE("Import: unknown extensions and reader errors are reported", "[io][import]") {
    const cre::test::TempFile unknown("cre_import", ".xyz");
    REQUIRE(cre::test::writeFile(unknown.path(), kObj));
    CHECK_THAT(cre::io::importMesh(unknown.path()).error,
               ContainsSubstring("unsupported mesh file type '.xyz'") && ContainsSubstring("cre_import"));
    CHECK_THAT(cre::io::importMesh("no_extension").error, ContainsSubstring("unsupported mesh file type ''"));

    // The right reader runs: PLY text in a .stl file is not an STL.
    const cre::test::TempFile wrong("cre_import", ".stl");
    REQUIRE(cre::test::writeFile(wrong.path(), kPly));
    CHECK_FALSE(cre::io::importMesh(wrong.path()).ok());

    CHECK_THAT(cre::io::importMesh(unknown.path().parent_path() / "cre_no_such_mesh_9e2b.fbx").error,
               ContainsSubstring("cre_no_such_mesh_9e2b.fbx"));
}
