// The .cre project format v1 (io/project/project.h, ADR-020; PRD M4 "Paint layers survive
// .cre save/load bit-exactly", PRD D11).

#include "io/image/image_io.h"
#include "io/project/project.h"
#include "io/project/project_blobs.h"
#include "io/project/zip_archive.h"
#include "io/project_test_support.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <bit>
#include <fstream>
#include <map>

namespace cre {
namespace {

using namespace project_test;
using test::TempFile;

std::string textOf(const std::vector<uint8_t>& bytes) { return std::string(bytes.begin(), bytes.end()); }
std::vector<uint8_t> bytesOf(const std::string& text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

std::vector<uint8_t> fileBytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

void writeBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    REQUIRE(
        test::writeFile(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size())));
}

// Copies the archive at `from` to `to`, replacing the entries named in `changes` (or
// leaving them out where the change is empty).
void rewrite(const std::filesystem::path& from, const std::filesystem::path& to,
             const std::map<std::string, std::optional<std::vector<uint8_t>>>& changes) {
    io::ZipReader reader;
    REQUIRE(reader.open(from).empty());
    io::ZipWriter writer;
    REQUIRE(writer.open(to).empty());
    for (const std::string& name : reader.names()) {
        std::string error;
        std::optional<std::vector<uint8_t>> bytes = reader.read(name, uint64_t{1} << 32, error);
        REQUIRE(bytes);
        if (const auto change = changes.find(name); change != changes.end()) {
            if (!change->second) {
                continue;
            }
            bytes = change->second;
        }
        REQUIRE(writer.add(name, *bytes, io::ZipMethod::Store).empty());
    }
    REQUIRE(writer.close().empty());
}

json::Value manifestOf(const std::filesystem::path& path) {
    io::ZipReader reader;
    REQUIRE(reader.open(path).empty());
    std::string error;
    std::optional<std::vector<uint8_t>> bytes = reader.read("manifest.json", 1 << 20, error);
    REQUIRE(bytes);
    std::optional<json::Value> manifest = json::parse(textOf(*bytes), error);
    REQUIRE(manifest);
    return *manifest;
}

json::Value& memberOf(json::Value& object, std::string_view key) {
    auto& members = object.asObject();
    const auto found =
        std::find_if(members.begin(), members.end(), [&](const json::Member& m) { return m.first == key; });
    REQUIRE(found != members.end());
    return found->second;
}

struct Saved {
    Scene scene = makeScene();
    io::ProjectSettings settings = makeSettings();
    std::unique_ptr<paint::PaintDocument> paint = makePaint();
    TempFile file{"cre_project", ".cre"};

    Saved() {
        io::ProjectSave save{&scene, settings, {paint.get(), nullptr}};
        const io::ProjectSaveResult result = io::saveProject(file.path(), save);
        REQUIRE(result.ok());
    }
};

// A refusal: no project, and a message naming the file and saying `what`.
void requireRefused(const std::filesystem::path& path, const std::string& what) {
    const io::ProjectReadResult result = io::loadProject(path);
    INFO(result.error);
    REQUIRE_FALSE(result.ok());
    CHECK_FALSE(result.cancelled);
    CHECK(result.error.find(what) != std::string::npos);
}

} // namespace

TEST_CASE("a project round-trips every level, layer, mask, material and paint layer bit for bit",
          "[io][project]") {
    Saved saved;
    const io::ProjectReadResult loaded = io::loadProject(saved.file.path());
    INFO(loaded.error);
    REQUIRE(loaded.ok());
    const io::ProjectLoad& project = *loaded.project;
    CHECK(project.warnings.empty());

    REQUIRE(project.scene.objects.size() == 2);
    for (std::size_t n = 0; n < 2; ++n) {
        INFO("object " << n);
        const SceneObject& a = saved.scene.objects[n];
        const SceneObject& b = project.scene.objects[n];
        CHECK(a.name == b.name);
        CHECK(a.visible == b.visible);
        requireSameRaw(a.mesh, b.mesh); // every array of every level, active level, currency
        CHECK(sameBits(a.mesh.base().uvs, b.mesh.base().uvs));
        for (std::size_t k = 0; k < a.mesh.levelCount(); ++k) {
            CHECK(sameBits(a.mesh.level(k).uvs, b.mesh.level(k).uvs));
        }
    }
    CHECK(project.scene.objects[0].mesh.levelData(3).detail[1].x == 0.0f);
    CHECK(std::signbit(project.scene.objects[0].mesh.levelData(3).detail[1].x));

    REQUIRE(project.settings.materials.size() == 2);
    CHECK(project.settings.materials[0] == saved.settings.materials[0]);
    CHECK_FALSE(project.settings.materials[1].has_value());
    CHECK(project.settings.lights == saved.settings.lights);
    REQUIRE(project.settings.camera);
    CHECK(sameCamera(*project.settings.camera, *saved.settings.camera));
    for (int slot = 1; slot <= CameraBookmarks::kCount; ++slot) {
        INFO("bookmark " << slot);
        const std::optional<Camera> a = saved.settings.bookmarks.recall(slot);
        const std::optional<Camera> b = project.settings.bookmarks.recall(slot);
        REQUIRE(a.has_value() == b.has_value());
        if (a) {
            CHECK(sameCamera(*a, *b));
        }
    }

    REQUIRE(project.paint.size() == 2);
    REQUIRE(project.paint[0] != nullptr);
    CHECK(project.paint[1] == nullptr);
    requireSamePaint(*saved.paint, *project.paint[0]);
}

TEST_CASE("a level that is stale when saved loads as showing it would give", "[io][project]") {
    Scene scene;
    MultiresMesh mesh = makeSculptedSphere();
    REQUIRE(mesh.setActiveLevel(1));
    sculpt(mesh, 1, kBaseDetail, 99, 2); // levels 2 and 3 now wait to be re-smoothed
    REQUIRE_FALSE(mesh.isCurrent(2));
    scene.objects.push_back(SceneObject{"Stale", mesh, true});
    TempFile file("cre_project_stale", ".cre");
    REQUIRE(io::saveProject(file.path(), io::ProjectSave{&scene, {}, {}}).ok());
    const io::ProjectReadResult loaded = io::loadProject(file.path());
    REQUIRE(loaded.ok());
    CHECK(loaded.project->warnings.empty());
    undo_test::requireSameMesh(mesh, loaded.project->scene.objects[0].mesh);
    MultiresMesh shown = mesh;
    REQUIRE(shown.updateThrough(shown.highestLevel()));
    requireSameRaw(shown, loaded.project->scene.objects[0].mesh);
}

TEST_CASE("a project file holds the documented entries", "[io][project]") {
    Saved saved;
    io::ZipReader reader;
    REQUIRE(reader.open(saved.file.path()).empty());
    for (const char* name :
         {"manifest.json", "lights.json", "objects/0/base.bin", "objects/0/freeze0.f32",
          "objects/0/freeze2.f32", "objects/0/level1/detail.f32", "objects/0/level2/detail.f32",
          "objects/0/level2/layer1.f32", "objects/0/level2/layer2.f32", "objects/0/level3/detail.f32",
          "objects/0/level3/layer1.f32", "objects/0/material.json", "objects/0/paint/diffuse.json",
          "objects/0/paint/diffuse/layer1.1001.png", "objects/0/paint/diffuse/layer2.1002.png",
          "objects/0/paint/normal/layer1.1011.png", "objects/0/paint/bump/layer1.1001.exr",
          "objects/1/base.bin"}) {
        INFO(name);
        CHECK(reader.contains(name));
    }
    CHECK_FALSE(reader.contains("objects/1/material.json"));
    CHECK_FALSE(reader.contains("objects/0/freeze1.f32"));
    const json::Value manifest = manifestOf(saved.file.path());
    REQUIRE(manifest.find("format"));
    CHECK(manifest.find("format")->asString() == "cre-project");
    CHECK(manifest.find("version")->asNumber() == 1.0);
    CHECK_FALSE(std::filesystem::exists(saved.file.path().string() + ".tmp"));
}

TEST_CASE("blobs keep -0.0 and subnormals and refuse what they cannot be", "[io][project]") {
    const float tiny = std::numeric_limits<float>::denorm_min();
    std::vector<Vec3> offsets(130);
    offsets[0] = Vec3{-0.0f, 0.0f, 0.0f};
    offsets[129] = Vec3{tiny, -tiny, 1.0f};
    std::string error;
    const std::vector<uint8_t> blob = io::encodeOffsetsBlob(offsets);
    // Blocks 0 and 2 hold bits; block 1 is all +0.0 and is left out.
    CHECK(blob.size() == 16 + 8 + 2 * (4 + 64 * 12));
    const auto dense = io::decodeOffsetsDense(blob, offsets.size(), error);
    REQUIRE(dense);
    CHECK(sameBits(*dense, offsets));
    const auto sparse = io::decodeOffsetsSparse(blob, offsets.size(), error);
    REQUIRE(sparse);
    CHECK(sparse->allocatedBlocks() == 2);
    CHECK(std::signbit(sparse->at(0).x));
    CHECK(std::bit_cast<uint32_t>(sparse->at(129).y) == std::bit_cast<uint32_t>(-tiny));
    CHECK_FALSE(io::decodeOffsetsDense(blob, offsets.size() + 1, error));

    Mesh mesh = paint::test::makePlane(2);
    mesh.positions[3].x = -0.0f;
    const std::vector<uint8_t> meshBlob = io::encodeMeshBlob(mesh);
    const auto back = io::decodeMeshBlob(meshBlob, error);
    REQUIRE(back);
    CHECK(sameBits(back->positions, mesh.positions));
    CHECK(back->faces == mesh.faces);
    CHECK(back->corners == mesh.corners);
    CHECK(sameBits(back->uvs, mesh.uvs));

    SECTION("a corner naming a missing vertex") {
        std::vector<uint8_t> bad = meshBlob;
        const std::size_t corner0 = 16 + 16 + mesh.positions.size() * 12 + mesh.faces.size() * 8;
        bad[corner0] = 0xff;
        bad[corner0 + 1] = 0xff;
        CHECK_FALSE(io::decodeMeshBlob(bad, error));
        CHECK(error.find("vertex") != std::string::npos);
    }
    SECTION("a position that is not finite") {
        std::vector<uint8_t> bad = meshBlob;
        const uint32_t nan = std::bit_cast<uint32_t>(std::numeric_limits<float>::quiet_NaN());
        for (int i = 0; i < 4; ++i) {
            bad[32 + static_cast<std::size_t>(i)] = static_cast<uint8_t>(nan >> (8 * i));
        }
        CHECK_FALSE(io::decodeMeshBlob(bad, error));
    }
    SECTION("a truncated blob") {
        std::vector<uint8_t> bad(meshBlob.begin(), meshBlob.end() - 1);
        CHECK_FALSE(io::decodeMeshBlob(bad, error));
    }
    SECTION("a newer blob version") {
        std::vector<uint8_t> bad = meshBlob;
        bad[8] = 2;
        CHECK_FALSE(io::decodeMeshBlob(bad, error));
        CHECK(error.find("newer") != std::string::npos);
    }
    SECTION("the wrong kind") { CHECK_FALSE(io::decodeMeshBlob(blob, error)); }
    SECTION("a mask value outside 0 to 1") {
        const std::vector<float> mask = {0.0f, 1.5f};
        CHECK_FALSE(io::decodeMaskBlob(io::encodeMaskBlob(mask), 2, error));
    }
}

TEST_CASE("damaged, truncated and foreign files are refused cleanly", "[io][project]") {
    Saved saved;
    const std::vector<uint8_t> good = fileBytes(saved.file.path());
    TempFile bad("cre_project_bad", ".cre");

    SECTION("not a zip") {
        writeBytes(bad.path(), bytesOf("solid cube\nendsolid cube\n"));
        requireRefused(bad.path(), "zip");
    }
    SECTION("an empty file") {
        writeBytes(bad.path(), {});
        requireRefused(bad.path(), bad.path().filename().string());
    }
    SECTION("a missing file") { requireRefused(bad.path(), "no such file"); }
    SECTION("truncated anywhere") {
        for (const double fraction : {0.1, 0.5, 0.9, 0.999}) {
            INFO(fraction);
            const auto length = static_cast<std::ptrdiff_t>(static_cast<double>(good.size()) * fraction);
            writeBytes(bad.path(), std::vector<uint8_t>(good.begin(), good.begin() + length));
            const io::ProjectReadResult result = io::loadProject(bad.path());
            CHECK_FALSE(result.ok());
            CHECK_FALSE(result.error.empty());
        }
    }
    SECTION("a flipped byte inside a stored entry fails its checksum") {
        // The base mesh is stored, not deflated: find its bytes in the file and flip one.
        io::ZipReader reader;
        REQUIRE(reader.open(saved.file.path()).empty());
        std::string error;
        const std::vector<uint8_t> base = *reader.read("objects/0/base.bin", 1 << 30, error);
        const auto at = std::search(good.begin(), good.end(), base.begin(), base.end());
        REQUIRE(at != good.end());
        std::vector<uint8_t> damaged = good;
        damaged[static_cast<std::size_t>(at - good.begin()) + base.size() / 2] ^= 0x10;
        writeBytes(bad.path(), damaged);
        requireRefused(bad.path(), "checksum");
    }
    SECTION("a zip without a manifest") {
        rewrite(saved.file.path(), bad.path(), {{"manifest.json", std::nullopt}});
        requireRefused(bad.path(), "not a Cré project");
    }
    SECTION("a manifest that is not JSON") {
        rewrite(saved.file.path(), bad.path(), {{"manifest.json", bytesOf("{\"format\": ")}});
        requireRefused(bad.path(), "manifest.json");
    }
    SECTION("another program's zip") {
        rewrite(saved.file.path(), bad.path(),
                {{"manifest.json", bytesOf("{\"format\": \"other\", \"version\": 1}")}});
        requireRefused(bad.path(), "not a Cré project");
    }
    SECTION("an entry the manifest names is missing") {
        rewrite(saved.file.path(), bad.path(), {{"objects/0/level2/layer2.f32", std::nullopt}});
        requireRefused(bad.path(), "objects/0/level2/layer2.f32");
    }
    SECTION("a paint image is missing") {
        rewrite(saved.file.path(), bad.path(), {{"objects/0/paint/diffuse/layer2.1002.png", std::nullopt}});
        requireRefused(bad.path(), "layer2.1002.png");
    }
    SECTION("a paint image of the wrong size") {
        std::string error;
        const Image wrong = *Image::create(16, 16, 4, PixelType::UInt8, error);
        std::vector<uint8_t> png;
        REQUIRE(io::encodeImage("x.png", wrong, png).empty());
        rewrite(saved.file.path(), bad.path(), {{"objects/0/paint/diffuse/layer1.1001.png", png}});
        requireRefused(bad.path(), "diffuse.json");
    }
    SECTION("a level's vertex count that disagrees with the rebuilt level") {
        json::Value manifest = manifestOf(saved.file.path());
        json::Value& level =
            memberOf(memberOf(memberOf(manifest, "objects").asArray()[0], "levels").asArray()[1], "vertices");
        level = json::Value(level.asNumber() + 1.0);
        rewrite(saved.file.path(), bad.path(), {{"manifest.json", bytesOf(json::write(manifest))}});
        requireRefused(bad.path(), "vertices");
    }
    SECTION("a detail blob for another level") {
        io::ZipReader reader;
        REQUIRE(reader.open(saved.file.path()).empty());
        std::string error;
        const std::vector<uint8_t> level1 = *reader.read("objects/0/level1/detail.f32", 1 << 30, error);
        rewrite(saved.file.path(), bad.path(), {{"objects/0/level3/detail.f32", level1}});
        requireRefused(bad.path(), "objects/0/level3/detail.f32");
    }
    SECTION("two layers with one id") {
        json::Value manifest = manifestOf(saved.file.path());
        json::Value& layers =
            memberOf(memberOf(memberOf(manifest, "objects").asArray()[0], "levels").asArray()[1], "layers");
        memberOf(layers.asArray()[1], "id") = json::Value(1);
        rewrite(saved.file.path(), bad.path(), {{"manifest.json", bytesOf(json::write(manifest))}});
        requireRefused(bad.path(), "id");
    }
    SECTION("an active level the object does not have") {
        json::Value manifest = manifestOf(saved.file.path());
        memberOf(memberOf(manifest, "objects").asArray()[0], "activeLevel") = json::Value(4);
        rewrite(saved.file.path(), bad.path(), {{"manifest.json", bytesOf(json::write(manifest))}});
        requireRefused(bad.path(), "active level");
    }
}

TEST_CASE("a project from a newer Cré is refused, saying so; an older version number is malformed",
          "[io][project]") {
    Saved saved;
    TempFile newer("cre_project_newer", ".cre");
    json::Value manifest = manifestOf(saved.file.path());
    memberOf(manifest, "version") = json::Value(2);
    rewrite(saved.file.path(), newer.path(), {{"manifest.json", bytesOf(json::write(manifest))}});
    requireRefused(newer.path(), "newer version of Cré (project format 2");
    memberOf(manifest, "version") = json::Value(0);
    rewrite(saved.file.path(), newer.path(), {{"manifest.json", bytesOf(json::write(manifest))}});
    requireRefused(newer.path(), "version is 0");
}

TEST_CASE("saving reports progress, can be cancelled, and never leaves half a file", "[io][project]") {
    Saved saved;
    const std::vector<uint8_t> before = fileBytes(saved.file.path());
    std::vector<double> fractions;
    std::atomic<bool> cancel = false;
    io::ProjectControl control;
    control.cancel = &cancel;
    control.progress = [&](double fraction) {
        fractions.push_back(fraction);
        if (fractions.size() == 2) {
            cancel = true;
        }
    };
    io::ProjectSave save{&saved.scene, saved.settings, {saved.paint.get()}};
    const io::ProjectSaveResult cancelled = io::saveProject(saved.file.path(), save, control);
    CHECK(cancelled.cancelled);
    CHECK_FALSE(cancelled.ok());
    CHECK(fileBytes(saved.file.path()) == before); // the old file is untouched
    CHECK_FALSE(std::filesystem::exists(saved.file.path().string() + ".tmp"));

    fractions.clear();
    cancel = false;
    control.progress = [&](double fraction) { fractions.push_back(fraction); };
    REQUIRE(io::saveProject(saved.file.path(), save, control).ok());
    REQUIRE_FALSE(fractions.empty());
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    CHECK(fractions.back() == 1.0);

    const std::filesystem::path nowhere = saved.file.path().parent_path() / "no such folder" / "x.cre";
    const io::ProjectSaveResult failed = io::saveProject(nowhere, save);
    CHECK_FALSE(failed.ok());
    CHECK_FALSE(failed.error.empty());
}

TEST_CASE("loading reports progress and can be cancelled", "[io][project]") {
    Saved saved;
    std::vector<double> fractions;
    io::ProjectControl control;
    control.progress = [&](double fraction) { fractions.push_back(fraction); };
    REQUIRE(io::loadProject(saved.file.path(), control).ok());
    REQUIRE_FALSE(fractions.empty());
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    CHECK(fractions.back() == 1.0);

    std::atomic<bool> cancel = true;
    control.cancel = &cancel;
    const io::ProjectReadResult cancelled = io::loadProject(saved.file.path(), control);
    CHECK(cancelled.cancelled);
    CHECK_FALSE(cancelled.ok());
}

} // namespace cre
