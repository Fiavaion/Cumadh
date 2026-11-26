// Guide curves in a .cumadh project (io/project, ADR-020's optional entries, ADR-026): they
// round-trip bit for bit, files without them still open, stale sets are not written, and a
// damaged or oversized entry is refused from the manifest's counts before it is read.

#include "core/json/json.h"
#include "core/mesh/primitives.h"
#include "core/multires/guide_curves.h"
#include "io/project/project.h"
#include "io/project/project_blobs.h"
#include "io/project_file_support.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <random>

namespace cumadh {

using namespace project_test;
using test::TempFile;

namespace {

// A sphere at level 2 with two guide curves drawn on it (anchored from points of level 2).
Scene guidedScene() {
    Scene scene;
    scene.objects.push_back(SceneObject{"head", MultiresMesh(makeTestHead(3)), true});
    SceneObject& object = scene.objects.back();
    for (int k = 0; k < 2; ++k) {
        REQUIRE(object.mesh.addLevel().status == AddLevelStatus::Added);
    }
    std::mt19937 rng(9);
    const Mesh& level = object.mesh.level(2);
    object.guides.baseTopology = topologyHash(object.mesh.base());
    for (int c = 0; c < 2; ++c) {
        GuideCurve curve;
        for (int i = 0; i < 5 + 3 * c; ++i) {
            const uint32_t face = static_cast<uint32_t>(rng() % level.faceCount());
            const std::span<const uint32_t> v = level.faceVertices(face);
            const std::optional<SurfaceAnchor> anchor =
                anchorAt(object.mesh, 2, face, {v[0], v[1], v[2]}, Vec3{0.2f, 0.3f, 0.5f});
            REQUIRE(anchor);
            curve.points.push_back(*anchor);
        }
        object.guides.curves.push_back(std::move(curve));
    }
    return scene;
}

void save(const Scene& scene, const std::filesystem::path& path) {
    const io::ProjectSave project{&scene, {}, {}};
    const io::ProjectSaveResult result = io::saveProject(path, project);
    INFO(result.error);
    REQUIRE(result.ok());
}

} // namespace

TEST_CASE("Guide curves survive saving and opening a project bit for bit", "[io][project][guides]") {
    const Scene scene = guidedScene();
    TempFile file("cumadh_project_guides", ".cumadh");
    save(scene, file.path());
    json::Value manifest = manifestOf(file.path());
    const json::Value& entry = memberOf(memberOf(manifest, "objects").asArray()[0], "guideCurves");
    CHECK(entry.find("curves")->asNumber() == 2);
    CHECK(entry.find("points")->asNumber() == 13);

    const io::ProjectReadResult loaded = io::loadProject(file.path());
    INFO(loaded.error);
    REQUIRE(loaded.ok());
    const SceneObject& object = loaded.project->scene.objects.at(0);
    CHECK(object.guides == scene.objects[0].guides);
    CHECK(guidePolylines(object.guides, object.mesh, 2) ==
          guidePolylines(scene.objects[0].guides, scene.objects[0].mesh, 2));
}

// Format v2's two optional per-object entries together: Auto UV's controls (ADR-025) and
// guide curves (ADR-026) on one object, each read back as written.
TEST_CASE("Guide curves and Auto UV controls on one object both survive a round trip",
          "[io][project][guides][uv]") {
    Scene scene = guidedScene();
    SceneObject& head = scene.objects[0];
    const std::size_t count = head.mesh.base().vertexCount();
    for (std::size_t v = 0; v < count; ++v) {
        head.uvControls.protect.push_back(v % 2 == 0 ? 1.0f : 0.0f);
        head.uvControls.seams.push_back(v % 7 == 0 ? 1.0f : 0.0f);
    }
    TempFile file("cumadh_project_guides_uv", ".cumadh");
    save(scene, file.path());
    json::Value manifest = manifestOf(file.path());
    const json::Value& entry = memberOf(manifest, "objects").asArray()[0];
    CHECK(entry.find("guideCurves") != nullptr);
    CHECK(entry.find("uvControls") != nullptr);

    const io::ProjectReadResult loaded = io::loadProject(file.path());
    INFO(loaded.error);
    REQUIRE(loaded.ok());
    const SceneObject& object = loaded.project->scene.objects.at(0);
    CHECK(object.guides == head.guides);
    CHECK(object.uvControls.protect == head.uvControls.protect);
    CHECK(object.uvControls.attract.empty());
    CHECK(object.uvControls.seams == head.uvControls.seams);
}

TEST_CASE("A project without guide curves opens with none, and stale curves are not written",
          "[io][project][guides]") {
    Saved saved; // the M4 test project: written without the key, as every older file
    const io::ProjectReadResult loaded = io::loadProject(saved.file.path());
    REQUIRE(loaded.ok());
    for (const SceneObject& object : loaded.project->scene.objects) {
        CHECK(object.guides.empty());
    }

    Scene scene = guidedScene();
    scene.objects[0].guides.baseTopology ^= 1; // drawn on another base (before a remesh)
    TempFile file("cumadh_project_stale_guides", ".cumadh");
    save(scene, file.path());
    json::Value manifest = manifestOf(file.path());
    CHECK(memberOf(manifest, "objects").asArray()[0].find("guideCurves") == nullptr);
}

TEST_CASE("Damaged or oversized guide curve entries are refused", "[io][project][guides][limits]") {
    const Scene scene = guidedScene();
    TempFile good("cumadh_project_guides_good", ".cumadh");
    save(scene, good.path());
    TempFile bad("cumadh_project_guides_bad", ".cumadh");
    const auto withManifest = [&](auto&& change) {
        json::Value manifest = manifestOf(good.path());
        change(memberOf(memberOf(manifest, "objects").asArray()[0], "guideCurves"));
        rewrite(good.path(), bad.path(), {{"manifest.json", bytesOf(json::write(manifest))}});
    };

    SECTION("more points listed than the entry holds") {
        withManifest([](json::Value& entry) { memberOf(entry, "points") = json::Value(14); });
        requireRefused(bad.path(), "guides.bin");
    }
    SECTION("a count the budget cannot hold is refused before anything is read") {
        withManifest([](json::Value& entry) { memberOf(entry, "points") = json::Value(60'000'000); });
        io::ProjectControl control;
        control.budget = MemoryBudget{64ull << 20, 0};
        requireRefused(bad.path(), "of memory to open (objects/0/guides.bin)", control);
    }
    SECTION("a curve of one point") {
        withManifest([](json::Value& entry) { memberOf(entry, "points") = json::Value(3); });
        requireRefused(bad.path(), "at least one curve of at least two points");
    }
    SECTION("a point on a face the base does not have") {
        GuideCurves guides = scene.objects[0].guides;
        guides.curves[0].points[0].face = scene.objects[0].mesh.base().faceCount();
        rewrite(good.path(), bad.path(), {{"objects/0/guides.bin", io::encodeGuidesBlob(guides)}});
        requireRefused(bad.path(), "names a face corner the base does not have");
    }
    SECTION("a point outside its face") {
        GuideCurves guides = scene.objects[0].guides;
        guides.curves[1].points[2].s = 1.5f;
        rewrite(good.path(), bad.path(), {{"objects/0/guides.bin", io::encodeGuidesBlob(guides)}});
        requireRefused(bad.path(), "lies outside its face");
    }
    SECTION("curves drawn on another base are left out with a warning") {
        GuideCurves guides = scene.objects[0].guides;
        guides.baseTopology ^= 1;
        rewrite(good.path(), bad.path(), {{"objects/0/guides.bin", io::encodeGuidesBlob(guides)}});
        const io::ProjectReadResult loaded = io::loadProject(bad.path());
        REQUIRE(loaded.ok());
        CHECK(loaded.project->scene.objects[0].guides.empty());
        REQUIRE(loaded.project->warnings.size() == 1);
        CHECK(loaded.project->warnings[0].find("guide curves") != std::string::npos);
    }
}

} // namespace cumadh
