// Autosave's copy of a project (io/project/project_snapshot.h, ADR-028): written through the
// same entry writer as Save, it is the same file but for the final-position hashes; it is
// independent of the scene once taken; its size is known before it is taken.

#include "core/mesh/primitives.h"
#include "io/project/project_snapshot.h"
#include "io/project_file_support.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdio>

using namespace cumadh;
using namespace cumadh::project_test;

namespace {

// Every entry of the archive at `path` but the manifest, by name.
std::map<std::string, std::vector<uint8_t>> entriesOf(const std::filesystem::path& path) {
    io::ZipReader reader;
    REQUIRE(reader.open(path).empty());
    std::map<std::string, std::vector<uint8_t>> entries;
    for (const std::string& name : reader.names()) {
        std::string error;
        std::optional<std::vector<uint8_t>> bytes = reader.read(name, uint64_t{1} << 32, error);
        REQUIRE(bytes);
        entries.emplace(name, std::move(*bytes));
    }
    return entries;
}

// The manifest with every level's "finalHash" taken out.
json::Value withoutHashes(json::Value manifest) {
    for (json::Value& object : memberOf(manifest, "objects").asArray()) {
        for (json::Value& level : memberOf(object, "levels").asArray()) {
            auto& members = level.asObject();
            members.erase(std::remove_if(members.begin(), members.end(),
                                         [](const json::Member& m) { return m.first == "finalHash"; }),
                          members.end());
        }
    }
    return manifest;
}

bool hasHashes(const json::Value& manifest) {
    for (const json::Value& object : manifest.find("objects")->asArray()) {
        for (const json::Value& level : object.find("levels")->asArray()) {
            if (level.find("finalHash") != nullptr) {
                return true;
            }
        }
    }
    return false;
}

void requireSameScenes(const Scene& a, const Scene& b) {
    REQUIRE(a.objects.size() == b.objects.size());
    for (std::size_t n = 0; n < a.objects.size(); ++n) {
        const MultiresMesh& x = a.objects[n].mesh;
        const MultiresMesh& y = b.objects[n].mesh;
        REQUIRE(x.levelCount() == y.levelCount());
        CHECK(x.activeLevel() == y.activeLevel());
        for (std::size_t k = 0; k < x.levelCount(); ++k) {
            INFO("object " << n << " level " << k);
            CHECK(sameBits(x.level(k).positions, y.level(k).positions));
            CHECK(sameBits(x.level(k).freeze, y.level(k).freeze));
            if (k > 0) {
                CHECK(sameBits(x.levelData(k).detail, y.levelData(k).detail));
                requireSameLayers(x.levelData(k).layers, y.levelData(k).layers);
            }
        }
    }
}

} // namespace

TEST_CASE("An autosave copy writes the file Save writes, without the final-position hashes",
          "[io][project][autosave]") {
    const Saved saved; // the full test scene with paint, saved by saveProject
    const io::ProjectSave save{&saved.scene, saved.settings, {saved.paint.get(), nullptr}};
    const std::unique_ptr<io::ProjectSnapshot> snapshot = io::snapshotProject(save);
    TempFile copy("cumadh_project_autosave", ".cumadh");
    const io::ProjectSaveResult written = io::writeProjectSnapshot(copy.path(), *snapshot);
    INFO(written.error);
    REQUIRE(written.ok());

    // Every entry but the manifest is the same bytes; the manifests differ only by the hashes.
    std::map<std::string, std::vector<uint8_t>> a = entriesOf(saved.file.path());
    std::map<std::string, std::vector<uint8_t>> b = entriesOf(copy.path());
    a.erase("manifest.json");
    b.erase("manifest.json");
    REQUIRE(a.size() == b.size());
    for (const auto& [name, bytes] : a) {
        INFO(name);
        REQUIRE(b.count(name) == 1);
        if (name.ends_with(".exr")) {
            // OpenImageIO stamps an EXR's header with the second it was written (capDate,
            // LESSON-TEST-038); its texels are compared decoded below (requireSamePaint).
            CHECK(b.at(name).size() == bytes.size());
            continue;
        }
        const bool same = b.at(name) == bytes; // not printed: entries are megabytes
        CHECK(same);
    }
    const json::Value savedManifest = manifestOf(saved.file.path());
    const json::Value copyManifest = manifestOf(copy.path());
    CHECK(hasHashes(savedManifest));
    CHECK_FALSE(hasHashes(copyManifest));
    CHECK(json::write(withoutHashes(savedManifest)) == json::write(copyManifest));

    const io::ProjectReadResult read = io::loadProject(copy.path());
    INFO(read.error);
    REQUIRE(read.ok());
    CHECK(read.project->warnings.empty());
    requireSameScenes(saved.scene, read.project->scene);
    REQUIRE(read.project->paint.size() == 2);
    REQUIRE(read.project->paint[0] != nullptr);
    requireSamePaint(*saved.paint, *read.project->paint[0]);
}

TEST_CASE("An autosave copy keeps the scene as it was when it was taken", "[io][project][autosave]") {
    Scene scene = makeScene();
    const Scene before = scene;
    const io::ProjectSave save{&scene, makeSettings(), {}};
    const std::unique_ptr<io::ProjectSnapshot> snapshot = io::snapshotProject(save);
    // The scene moves on after the copy (the next stroke), before the copy is written.
    sculpt(scene.objects[0].mesh, 2, kBaseDetail, 99);
    const uint32_t layer = addLayer(scene.objects[0].mesh, 2, "After");
    sculpt(scene.objects[0].mesh, 2, layer, 98);

    TempFile copy("cumadh_project_autosave_before", ".cumadh");
    REQUIRE(io::writeProjectSnapshot(copy.path(), *snapshot).ok());
    const io::ProjectReadResult read = io::loadProject(copy.path());
    INFO(read.error);
    REQUIRE(read.ok());
    requireSameScenes(before, read.project->scene);
}

TEST_CASE("The size of an autosave copy is known before it is taken", "[io][project][autosave]") {
    const Saved saved;
    const io::ProjectSave save{&saved.scene, saved.settings, {saved.paint.get(), nullptr}};
    const uint64_t estimate = io::estimateSnapshotBytes(save);
    const std::unique_ptr<io::ProjectSnapshot> snapshot = io::snapshotProject(save);
    CHECK(snapshot->bytes() == estimate);
    // At least the detail of every level, and the paint's images (two 512^2 RGBA8 layer
    // tiles, one 1024^2 RGBA16, one 512^2 two-channel float).
    uint64_t detail = 0;
    for (const SceneObject& object : saved.scene.objects) {
        for (std::size_t k = 1; k < object.mesh.levelCount(); ++k) {
            detail += object.mesh.levelData(k).detail.size() * sizeof(Vec3);
        }
    }
    const uint64_t paint = 2 * 512 * 512 * 4 + 1024 * 1024 * 8 + 512 * 512 * 8;
    CHECK(estimate >= detail + paint);
}

// Run by hand (`cumadh_tests "[.autosave-timing]"`): how long the copy (what autosave holds the
// mesh lock for) and the write take at a large level. Reported in docs/STATUS.md.
TEST_CASE("Autosave copy and write times at a large level", "[.autosave-timing]") {
    using Clock = std::chrono::steady_clock;
    MultiresMesh mesh(makeQuadSphere(8)); // 384 quads
    while (mesh.level(mesh.highestLevel()).vertexCount() < 6'000'000) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
    sculpt(mesh, mesh.highestLevel(), kBaseDetail, 5, 7);
    Scene scene;
    scene.objects.push_back(SceneObject{"large", std::move(mesh), true});
    const io::ProjectSave save{&scene, {}, {}};
    const auto start = Clock::now();
    const std::unique_ptr<io::ProjectSnapshot> snapshot = io::snapshotProject(save);
    const auto copied = Clock::now();
    TempFile file("cumadh_autosave_timing", ".cumadh");
    REQUIRE(io::writeProjectSnapshot(file.path(), *snapshot).ok());
    const auto written = Clock::now();
    const auto ms = [](auto d) { return std::chrono::duration<double, std::milli>(d).count(); };
    std::printf(
        "autosave timing: %zu vertices at level %zu, copy %.1f ms (%.1f MB), write %.1f ms (%.1f MB)\n",
        static_cast<std::size_t>(
            scene.objects[0].mesh.level(scene.objects[0].mesh.highestLevel()).vertexCount()),
        scene.objects[0].mesh.highestLevel(), ms(copied - start),
        static_cast<double>(snapshot->bytes()) / 1e6, ms(written - copied),
        static_cast<double>(std::filesystem::file_size(file.path())) / 1e6);
}
