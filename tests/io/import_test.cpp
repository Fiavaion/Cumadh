// Import dispatch by file extension.

#include "io/import.h"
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

void checkTriangleImports(std::string_view extension, std::string_view contents) {
    INFO("extension " << extension);
    const cumadh::test::TempFile file("cumadh_import", extension);
    REQUIRE(cumadh::test::writeFile(file.path(), contents));
    // Every reader gives exactly one object; the single-mesh formats name it after the
    // file, FBX after its node.
    const cumadh::io::SceneReadResult result = cumadh::io::importScene(file.path());
    REQUIRE(result.ok());
    REQUIRE(result.scene.objects.size() == 1);
    const cumadh::SceneObject& object = result.scene.objects[0];
    CHECK(object.name == (cumadh::io::findImportFormat(file.path())->severalObjects
                              ? std::string("T")
                              : cumadh::io::objectNameForFile(file.path())));
    CHECK(object.visible);
    CHECK(object.mesh.base().vertexCount() == 3);
    CHECK(object.mesh.base().faceCount() == 1);

    // Combining a single object changes nothing.
    cumadh::io::ImportOptions combine;
    combine.combineObjects = true;
    const cumadh::io::SceneReadResult combined = cumadh::io::importScene(file.path(), combine);
    REQUIRE(combined.ok());
    REQUIRE(combined.scene.objects.size() == 1);
    CHECK(combined.scene.objects[0].name == object.name);
    CHECK(combined.scene.objects[0].mesh.base().vertexCount() == 3);
}

} // namespace

TEST_CASE("Import: every format is listed and found case-insensitively", "[io][import]") {
    const auto formats = cumadh::io::importFormats();
    REQUIRE(formats.size() == 4);
    CHECK(formats[0].extension == ".obj");

    for (const std::string_view name : {"model.OBJ", "model.Fbx", "model.ply", "model.STL"}) {
        INFO(name);
        CHECK(cumadh::io::findImportFormat(name) != nullptr);
    }
    CHECK(cumadh::io::findImportFormat("model.obj.bak") == nullptr);
    CHECK(cumadh::io::findImportFormat("no_extension") == nullptr);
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
    const cumadh::test::TempFile unknown("cumadh_import", ".xyz");
    REQUIRE(cumadh::test::writeFile(unknown.path(), kObj));
    CHECK_THAT(cumadh::io::importScene(unknown.path()).error,
               ContainsSubstring("unsupported mesh file type '.xyz'") && ContainsSubstring("cumadh_import"));
    CHECK_THAT(cumadh::io::importScene("no_extension").error,
               ContainsSubstring("unsupported mesh file type ''"));

    // The right reader runs: PLY text in a .stl file is not an STL.
    const cumadh::test::TempFile wrong("cumadh_import", ".stl");
    REQUIRE(cumadh::test::writeFile(wrong.path(), kPly));
    CHECK_FALSE(cumadh::io::importScene(wrong.path()).ok());

    CHECK_THAT(cumadh::io::importScene(unknown.path().parent_path() / "cumadh_no_such_mesh_9e2b.fbx").error,
               ContainsSubstring("cumadh_no_such_mesh_9e2b.fbx"));
}

// QA 2026-10: a PNG renamed .obj, an empty file and an OBJ of points imported as an
// empty scene ("0 vertices, 0 triangles, imported") and replaced the user's model.
TEST_CASE("Import: a file without a single face is refused", "[io][import]") {
    const std::string png("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\x01\0\0\0\x01\x08\x02\0\0\0", 33);
    for (const std::string_view contents :
         {std::string_view(png), std::string_view(""), std::string_view("v 0 0 0\nv 1 0 0\nv 0 1 0\n")}) {
        const cumadh::test::TempFile file("cumadh_import", ".obj");
        REQUIRE(cumadh::test::writeFile(file.path(), contents));
        const cumadh::io::SceneReadResult result = cumadh::io::importScene(file.path());
        CHECK_FALSE(result.ok());
        CHECK_THAT(result.error,
                   ContainsSubstring("holds no polygons") && ContainsSubstring("Wavefront OBJ"));
    }
}
