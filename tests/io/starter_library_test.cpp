// The starter library (src/io/starter_library.h; fix request C-003, MUDBOX_PARITY §11 "Create
// menu"): the shipped index reads, every starter it names is a sculpting base (quads, UVs,
// closed unless it is the plane, subdividable), and every one records its source and licence.

#include "core/multires/subdivision.h"
#include "io/import.h"
#include "io/starter_library.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

using namespace cumadh;
using namespace cumadh::io;

namespace {

std::filesystem::path startersDir() { return std::filesystem::path(CUMADH_ASSETS_DIR) / "starters"; }

std::string withEntry(const std::string& entry) {
    return R"({"format": "cumadh-starter-library", "version": 1, "entries": [)" + entry + "]}";
}

} // namespace

TEST_CASE("The shipped starter library lists the primitives first", "[io][starters]") {
    std::string error;
    const std::optional<StarterLibrary> library = loadStarterLibrary(startersDir(), error);
    INFO(error);
    REQUIRE(library);
    REQUIRE(library->entries.size() >= 5);
    const char* primitives[] = {"sphere", "cube", "plane", "cylinder", "torus"};
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(library->entries[i].id == primitives[i]);
        CHECK(library->entries[i].kind == StarterKind::Primitive);
    }
}

TEST_CASE("Every starter is a sculpting base with a recorded licence", "[io][starters]") {
    std::string error;
    const std::optional<StarterLibrary> library = loadStarterLibrary(startersDir(), error);
    REQUIRE(library);
    for (const StarterEntry& entry : library->entries) {
        INFO(entry.id);
        CHECK(!entry.source.empty());
        CHECK(!entry.licence.empty());
        const SceneReadResult read = importScene(entry.file);
        INFO(read.error);
        REQUIRE(read.ok());
        REQUIRE(read.scene.objects.size() == 1);
        CHECK(read.scene.objects.front().name == entry.name); // the Objects panel shows the menu's name
        const Mesh& mesh = read.scene.objects.front().mesh.active();
        uint64_t quads = 0;
        for (const Face& face : mesh.faces) {
            quads += face.cornerCount == 4 ? 1 : 0;
        }
        CHECK(static_cast<double>(quads) >= 0.98 * mesh.faceCount());
        CHECK(mesh.uvs.size() == mesh.corners.size());
        const Adjacency adjacency = buildAdjacency(mesh);
        uint64_t borders = 0;
        uint64_t nonManifold = 0;
        for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
            borders += adjacency.isBoundaryEdge(e) ? 1 : 0;
            nonManifold += adjacency.isNonManifoldEdge(e) ? 1 : 0;
        }
        CHECK(nonManifold == 0);
        CHECK((borders == 0) == (entry.id != "plane"));
        const SubdivisionResult finer = subdivide(mesh, mesh.positions);
        INFO(finer.error);
        CHECK(finer.ok());
    }
}

TEST_CASE("A starter index refuses an entry without a licence, id or known kind", "[io][starters]") {
    const std::filesystem::path folder = startersDir();
    std::string error;
    const std::string good =
        R"({"id": "a", "name": "A", "kind": "primitive", "file": "a.obj", "source": "s", "licence": "CC0-1.0"})";
    REQUIRE(parseStarterIndex(withEntry(good), folder, error));

    CHECK_FALSE(parseStarterIndex(
        withEntry(R"({"id": "a", "name": "A", "kind": "primitive", "file": "a.obj", "source": "s"})"), folder,
        error));
    CHECK(error.find("licence") != std::string::npos);
    CHECK_FALSE(
        parseStarterIndex(withEntry(R"({"id": "A b", "name": "A", "kind": "primitive", "file": "a.obj",
                                               "source": "s", "licence": "l"})"),
                          folder, error));
    CHECK_FALSE(parseStarterIndex(withEntry(R"({"id": "a", "name": "A", "kind": "animal", "file": "a.obj",
                                               "source": "s", "licence": "l"})"),
                                  folder, error));
    CHECK_FALSE(parseStarterIndex(withEntry(R"({"id": "a", "name": "A", "kind": "model", "file": "../a.obj",
                                               "source": "s", "licence": "l"})"),
                                  folder, error));
    CHECK_FALSE(parseStarterIndex(withEntry(good + ", " + good), folder, error));
    CHECK(error.find("twice") != std::string::npos);
}
