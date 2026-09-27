// Import dispatch by file extension.

#include "io/import.h"
#include "io/obj.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

fs::path writeTempFile(const std::string& name, const std::string& text) {
    const fs::path path = fs::temp_directory_path() / name;
    std::ofstream(path, std::ios::binary) << text;
    return path;
}

} // namespace

TEST_CASE("Import: OBJ is listed and found case-insensitively", "[io][import]") {
    REQUIRE_FALSE(cre::io::importFormats().empty());
    CHECK(cre::io::importFormats()[0].extension == ".obj");

    const cre::io::ImportFormat* format = cre::io::findImportFormat("model.OBJ");
    REQUIRE(format != nullptr);
    CHECK(format->extension == ".obj");
    CHECK(cre::io::findImportFormat("model.obj.bak") == nullptr);
    CHECK(cre::io::findImportFormat("no_extension") == nullptr);
}

TEST_CASE("Import: an OBJ file is read through the dispatch", "[io][import]") {
    const fs::path path = writeTempFile("cre_import_test.Obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    const cre::io::ImportResult result = cre::io::importMesh(path);
    fs::remove(path);
    REQUIRE(result.ok());
    CHECK(result.mesh.vertexCount() == 3);
    CHECK(result.mesh.faceCount() == 1);
}

TEST_CASE("Import: unknown extensions and reader errors are reported", "[io][import]") {
    const cre::io::ImportResult unknown = cre::io::importMesh("mesh.xyz");
    CHECK_FALSE(unknown.ok());
    CHECK(unknown.error.find(".xyz") != std::string::npos);

    const cre::io::ImportResult missing =
        cre::io::importMesh(fs::temp_directory_path() / "cre_missing_file.obj");
    CHECK_FALSE(missing.ok());
}
