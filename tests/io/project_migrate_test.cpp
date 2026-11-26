// The .cumadh migration hook (io/project/project_migrate.h, ADR-028): older manifests are
// upgraded by an explicit chain of steps, oldest first, before anything else is read; the
// format's own chain has a step for every older version; a version 1 file goes through the
// 1-to-2 step and opens as a format 1 reader read it.

#include "io/project/project_migrate.h"
#include "io/project_file_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>

using namespace cumadh;
using namespace cumadh::project_test;

namespace {

// Appends `tag` to the manifest's "log" list (made on first use).
bool appendLog(json::Value& manifest, const char* tag) {
    for (json::Member& member : manifest.asObject()) {
        if (member.first == "log") {
            member.second.asArray().emplace_back(tag);
            return true;
        }
    }
    manifest.asObject().emplace_back("log", json::Array{json::Value(tag)});
    return true;
}

bool step1(json::Value& manifest, std::string&) { return appendLog(manifest, "1"); }
bool step2(json::Value& manifest, std::string&) { return appendLog(manifest, "2"); }
bool step3(json::Value& manifest, std::string&) { return appendLog(manifest, "3"); }
bool refuse(json::Value&, std::string& error) {
    error = "the camera block is unreadable";
    return false;
}

json::Value manifestOfVersion(int version) {
    return json::Object{{"format", "cumadh-project"}, {"version", version}, {"objects", json::Array{}}};
}

std::string logOf(const json::Value& manifest) {
    std::string text;
    if (const json::Value* log = manifest.find("log"); log != nullptr) {
        for (const json::Value& entry : log->asArray()) {
            text += entry.asString();
        }
    }
    return text;
}

bool hasKey(const json::Value& object, std::string_view key) { return object.find(key) != nullptr; }

} // namespace

TEST_CASE("Upgrade steps run oldest first from the file's version and set the target version",
          "[io][project][migrate]") {
    // Listed out of order on purpose: the chain is found by `from`, not by position.
    const io::project::MigrationStep steps[] = {
        {3, "3 to 4", &step3}, {1, "1 to 2", &step1}, {2, "2 to 3", &step2}};
    std::string error;

    json::Value fromOne = manifestOfVersion(1);
    REQUIRE(io::project::migrateManifest(fromOne, 1, 4, steps, error));
    CHECK(logOf(fromOne) == "123");
    CHECK(fromOne.find("version")->asNumber() == 4.0);

    json::Value fromTwo = manifestOfVersion(2);
    REQUIRE(io::project::migrateManifest(fromTwo, 2, 4, steps, error));
    CHECK(logOf(fromTwo) == "23");

    json::Value current = manifestOfVersion(4);
    REQUIRE(io::project::migrateManifest(current, 4, 4, steps, error));
    CHECK(logOf(current).empty());
    CHECK(current.find("version")->asNumber() == 4.0);
}

TEST_CASE("A missing or refusing upgrade step stops the open with a message", "[io][project][migrate]") {
    std::string error;
    SECTION("a gap in the chain") {
        const io::project::MigrationStep steps[] = {{1, "1 to 2", &step1}, {3, "3 to 4", &step3}};
        json::Value manifest = manifestOfVersion(1);
        CHECK_FALSE(io::project::migrateManifest(manifest, 1, 4, steps, error));
        CHECK(error == "there is no upgrade from project format 2");
    }
    SECTION("a step that refuses") {
        const io::project::MigrationStep steps[] = {{1, "1 to 2", &refuse}};
        json::Value manifest = manifestOfVersion(1);
        CHECK_FALSE(io::project::migrateManifest(manifest, 1, 2, steps, error));
        CHECK(error == "it cannot be upgraded from project format 1: the camera block is unreadable");
        CHECK(manifest.find("version")->asNumber() == 1.0); // not marked upgraded
    }
}

TEST_CASE("The format's own chain has one step for every older version", "[io][project][migrate]") {
    const std::span<const io::project::MigrationStep> steps = io::project::migrationSteps();
    REQUIRE(steps.size() == static_cast<std::size_t>(io::kProjectFormatVersion - 1));
    for (std::size_t i = 0; i < steps.size(); ++i) {
        CHECK(steps[i].from == static_cast<int>(i) + 1);
        CHECK(steps[i].apply != nullptr);
    }
}

TEST_CASE("The 1-to-2 step drops \"uvControls\" and keeps \"guideCurves\"", "[io][project][migrate]") {
    json::Value manifest = manifestOfVersion(1);
    json::Object object{{"name", "head"},
                        {"uvControls", json::Object{{"protect", "objects/0/uv_protect.f32"}}},
                        {"guideCurves", json::Object{{"file", "objects/0/guides.bin"}}}};
    manifest.asObject()[2].second.asArray().emplace_back(std::move(object));
    std::string error;
    REQUIRE(io::project::migrateManifest(manifest, 1, error));
    const json::Value& upgraded = manifest.find("objects")->asArray()[0];
    CHECK_FALSE(hasKey(upgraded, "uvControls"));
    CHECK(hasKey(upgraded, "guideCurves"));
    CHECK(upgraded.find("name")->asString() == "head");
    CHECK(manifest.find("version")->asNumber() == static_cast<double>(io::kProjectFormatVersion));
}

TEST_CASE("A version 1 file is upgraded on opening and reads as format 1 wrote it",
          "[io][project][migrate]") {
    // A current file with UV controls, relabelled as format 1 with its "uvControls" key and
    // mask entries left in: a format 1 reader ignored them, and so does the upgrade.
    Scene scene = makeScene();
    const std::size_t count = scene.objects[0].mesh.base().vertexCount();
    scene.objects[0].uvControls.protect.assign(count, 1.0f);
    TempFile file("cumadh_project_migrate", ".cumadh");
    REQUIRE(io::saveProject(file.path(), io::ProjectSave{&scene, makeSettings(), {}}).ok());
    const io::ProjectReadResult current = io::loadProject(file.path());
    INFO(current.error);
    REQUIRE(current.ok());
    CHECK(current.project->formatVersion == io::kProjectFormatVersion);
    CHECK_FALSE(current.project->scene.objects[0].uvControls.empty());

    json::Value manifest = manifestOf(file.path());
    REQUIRE(hasKey(manifest.find("objects")->asArray()[0], "uvControls"));
    memberOf(manifest, "version") = json::Value(1);
    TempFile old("cumadh_project_migrate_v1", ".cumadh");
    rewrite(file.path(), old.path(), {{"manifest.json", bytesOf(json::write(manifest))}});

    const io::ProjectReadResult read = io::loadProject(old.path());
    INFO(read.error);
    REQUIRE(read.ok());
    CHECK(read.project->formatVersion == 1);
    CHECK(read.project->warnings.empty());
    REQUIRE(read.project->scene.objects.size() == scene.objects.size());
    CHECK(read.project->scene.objects[0].uvControls.empty());
    for (std::size_t n = 0; n < scene.objects.size(); ++n) {
        const MultiresMesh& a = scene.objects[n].mesh;
        const MultiresMesh& b = read.project->scene.objects[n].mesh;
        REQUIRE(a.levelCount() == b.levelCount());
        for (std::size_t k = 0; k < a.levelCount(); ++k) {
            INFO("object " << n << " level " << k);
            CHECK(sameBits(a.level(k).positions, b.level(k).positions));
        }
    }
}
