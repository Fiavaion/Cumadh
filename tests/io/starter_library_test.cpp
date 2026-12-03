// The starter library (src/io/starter_library.h; fix request C-003, MUDBOX_PARITY §11 "Create
// menu"): the shipped index reads, every starter it names is a sculpting base (quads, UVs,
// closed unless it is the plane, subdividable), and every one records its source and licence.
// Cumadh's own animals (tools/build_animal_starters.py) are held to more: all quads, one
// closed piece, and mirrored across x = 0 so topological symmetry finds every partner.

#include "core/multires/subdivision.h"
#include "io/import.h"
#include "io/starter_library.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::io;

namespace {

std::filesystem::path startersDir() { return std::filesystem::path(CUMADH_ASSETS_DIR) / "starters"; }

std::string withEntry(const std::string& entry) {
    return R"({"format": "cumadh-starter-library", "version": 1, "entries": [)" + entry + "]}";
}

// How many vertices have no vertex at their mirror image across x = 0 (within `tolerance`).
std::size_t unmirroredVertices(const Mesh& mesh, float tolerance) {
    std::vector<Vec3> sorted = mesh.positions;
    std::sort(sorted.begin(), sorted.end(), [](const Vec3& a, const Vec3& b) { return a.y < b.y; });
    std::size_t missing = 0;
    for (const Vec3& p : mesh.positions) {
        auto it = std::lower_bound(sorted.begin(), sorted.end(), p.y - tolerance,
                                   [](const Vec3& a, float y) { return a.y < y; });
        bool found = false;
        for (; it != sorted.end() && it->y <= p.y + tolerance && !found; ++it) {
            found = std::abs(it->x + p.x) <= tolerance && std::abs(it->z - p.z) <= tolerance;
        }
        missing += found ? 0 : 1;
    }
    return missing;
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
        // Blender Studio's stylised hand and foot are 97 % and 96 % quads.
        CHECK(static_cast<double>(quads) >= 0.95 * mesh.faceCount());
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

TEST_CASE("Cumadh's own animal starters are all quads, one closed piece and mirrored", "[io][starters]") {
    std::string error;
    const std::optional<StarterLibrary> library = loadStarterLibrary(startersDir(), error);
    REQUIRE(library);
    std::vector<std::string> animals;
    for (const StarterEntry& entry : library->entries) {
        if (entry.kind != StarterKind::Animal) {
            continue;
        }
        INFO(entry.id);
        animals.push_back(entry.id);
        const SceneReadResult read = importScene(entry.file);
        REQUIRE(read.ok());
        const Mesh& mesh = read.scene.objects.front().mesh.active();
        CHECK(std::all_of(mesh.faces.begin(), mesh.faces.end(),
                          [](const Face& f) { return f.cornerCount == 4; }));
        const Adjacency adjacency = buildAdjacency(mesh);
        // One closed piece shaped like a sphere: V - E + F = 2.
        CHECK(static_cast<int64_t>(mesh.vertexCount()) - static_cast<int64_t>(adjacency.edges.size()) +
                  static_cast<int64_t>(mesh.faceCount()) ==
              2);
        CHECK(unmirroredVertices(mesh, 1e-4f) == 0);
    }
    // The ones fix request C-003 named, among the rest.
    for (const char* id : {"dog", "horse", "cow", "cat"}) {
        CHECK(std::find(animals.begin(), animals.end(), id) != animals.end());
    }
}

// World X symmetry mirrors strokes across x = 0. Blender Studio's bundle lays its models out side by
// side, and the first export kept that: the Head sat at x = 1.6 to 1.9, so its mirrored strokes
// landed in empty space (owner, hand test 2026-12-03).
TEST_CASE("Every starter is centred on x = 0, so World X symmetry mirrors across its middle",
          "[io][starters]") {
    std::string error;
    const std::optional<StarterLibrary> library = loadStarterLibrary(startersDir(), error);
    REQUIRE(library);
    for (const StarterEntry& entry : library->entries) {
        INFO(entry.id);
        const SceneReadResult read = importScene(entry.file);
        REQUIRE(read.ok());
        const Mesh& mesh = read.scene.objects.front().mesh.active();
        REQUIRE(!mesh.positions.empty());
        Vec3 lo = mesh.positions.front();
        Vec3 hi = lo;
        for (const Vec3& p : mesh.positions) {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
        }
        const float size = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
        CHECK(std::abs(lo.x + hi.x) / 2 <= 1e-4f * size);
    }
}

TEST_CASE("A starter index refuses an entry without a licence, id or known kind", "[io][starters]") {
    const std::filesystem::path folder = startersDir();
    std::string error;
    const std::string good =
        R"({"id": "a", "name": "A", "kind": "primitive", "file": "a.obj", "source": "s", "licence": "CC0-1.0"})";
    REQUIRE(parseStarterIndex(withEntry(good), folder, error));
    const std::optional<StarterLibrary> kinds = parseStarterIndex(
        withEntry(
            R"({"id": "h", "name": "H", "kind": "human", "file": "h.obj", "source": "s", "licence": "l"},
                     {"id": "d", "name": "D", "kind": "animal", "file": "d.obj", "source": "s", "licence": "l"})"),
        folder, error);
    REQUIRE(kinds);
    CHECK(kinds->entries[0].kind == StarterKind::Human);
    CHECK(kinds->entries[1].kind == StarterKind::Animal);

    CHECK_FALSE(parseStarterIndex(
        withEntry(R"({"id": "a", "name": "A", "kind": "primitive", "file": "a.obj", "source": "s"})"), folder,
        error));
    CHECK(error.find("licence") != std::string::npos);
    CHECK_FALSE(
        parseStarterIndex(withEntry(R"({"id": "A b", "name": "A", "kind": "primitive", "file": "a.obj",
                                               "source": "s", "licence": "l"})"),
                          folder, error));
    CHECK_FALSE(parseStarterIndex(withEntry(R"({"id": "a", "name": "A", "kind": "model", "file": "a.obj",
                                               "source": "s", "licence": "l"})"),
                                  folder, error));
    CHECK(error.find("kind") != std::string::npos);
    CHECK_FALSE(parseStarterIndex(withEntry(R"({"id": "a", "name": "A", "kind": "human", "file": "../a.obj",
                                               "source": "s", "licence": "l"})"),
                                  folder, error));
    CHECK_FALSE(parseStarterIndex(withEntry(good + ", " + good), folder, error));
    CHECK(error.find("twice") != std::string::npos);
}
