// .cumadh format v2: Auto UV's results and controls in a project (io/project, ADR-020 as
// amended by ADR-025): new UVs and the protect / attract / seam masks round-trip bit for
// bit, version 1 files still open (with no controls), and Auto UV leaves paint alone.

#include "io/project/project_blobs.h"
#include "io/project_file_support.h"
#include "uv/unwrap.h"
#include "uv/uv_commands.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>

using namespace cumadh;
using namespace cumadh::project_test;

namespace {

bool sameBits(const std::vector<Vec2>& a, const std::vector<Vec2>& b) {
    return a.size() == b.size() &&
           (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec2)) == 0);
}

bool sameUvs(const Mesh& a, const Mesh& b) { return sameBits(a.uvs, b.uvs); }

// The test scene with object 0 unwrapped by Auto UV and all three masks painted.
Scene unwrappedScene() {
    Scene scene = makeScene();
    SceneObject& head = scene.objects[0];
    const uv::UnwrapResult result = uv::unwrap(head.mesh.base(), {}, uv::UnwrapOptions{});
    REQUIRE(result.ok());
    uv::AutoUvCommand command(head.mesh, result.uvs);
    REQUIRE(command.redo());
    const std::size_t count = head.mesh.base().vertexCount();
    for (std::size_t v = 0; v < count; ++v) {
        head.uvControls.protect.push_back(v % 2 == 0 ? 1.0f : 0.0f);
        head.uvControls.attract.push_back(static_cast<float>(v % 5) / 4.0f);
        head.uvControls.seams.push_back(v % 7 == 0 ? 1.0f : 0.0f);
        head.uvControls.density.push_back(static_cast<float>(v % 3) / 2.0f);
    }
    head.uvControls.attract[1] = std::numeric_limits<float>::denorm_min(); // bits, not just values
    return scene;
}

} // namespace

TEST_CASE("Auto UV's UVs and controls survive a .cumadh round trip bit for bit", "[io][project][uv]") {
    const Scene scene = unwrappedScene();
    TempFile file("cumadh_project_uv", ".cumadh");
    REQUIRE(io::saveProject(file.path(), io::ProjectSave{&scene, makeSettings(), {}}).ok());
    {
        io::ZipReader reader;
        REQUIRE(reader.open(file.path()).empty());
        for (const char* name : {"objects/0/uv_protect.f32", "objects/0/uv_attract.f32",
                                 "objects/0/uv_seams.f32", "objects/0/uv_density.f32"}) {
            INFO(name);
            CHECK(reader.contains(name));
        }
        CHECK_FALSE(reader.contains("objects/1/uv_protect.f32")); // nothing painted there
    }
    const io::ProjectReadResult read = io::loadProject(file.path());
    INFO(read.error);
    REQUIRE(read.ok());
    const Scene& loaded = read.project->scene;
    REQUIRE(loaded.objects.size() == scene.objects.size());
    for (std::size_t n = 0; n < scene.objects.size(); ++n) {
        INFO("object " << n);
        const MultiresMesh& a = scene.objects[n].mesh;
        const MultiresMesh& b = loaded.objects[n].mesh;
        REQUIRE(a.levelCount() == b.levelCount());
        for (std::size_t k = 0; k < a.levelCount(); ++k) {
            INFO("level " << k);
            CHECK(sameUvs(a.level(k), b.level(k)));
        }
        const UvControls& ca = scene.objects[n].uvControls;
        const UvControls& cb = loaded.objects[n].uvControls;
        for (const auto mask :
             {uv::UvMask::Protect, uv::UvMask::Attract, uv::UvMask::Seams, uv::UvMask::Density}) {
            const std::vector<float>& va = uv::maskOf(ca, mask);
            const std::vector<float>& vb = uv::maskOf(cb, mask);
            REQUIRE(va.size() == vb.size());
            CHECK((va.empty() || std::memcmp(va.data(), vb.data(), va.size() * sizeof(float)) == 0));
        }
    }
}

TEST_CASE("A version 1 project still opens, with no UV controls", "[io][project][uv]") {
    const Scene scene = unwrappedScene();
    TempFile file("cumadh_project_v2", ".cumadh");
    REQUIRE(io::saveProject(file.path(), io::ProjectSave{&scene, makeSettings(), {}}).ok());
    // The same project as format 1 wrote it: version 1, no "uvControls", no uv_*.f32.
    json::Value manifest = manifestOf(file.path());
    memberOf(manifest, "version") = json::Value(1);
    json::Value& head = memberOf(manifest, "objects").asArray()[0];
    auto& members = head.asObject();
    members.erase(std::remove_if(members.begin(), members.end(),
                                 [](const json::Member& m) { return m.first == "uvControls"; }),
                  members.end());
    TempFile old("cumadh_project_v1", ".cumadh");
    rewrite(file.path(), old.path(),
            {{"manifest.json", bytesOf(json::write(manifest))},
             {"objects/0/uv_protect.f32", std::nullopt},
             {"objects/0/uv_attract.f32", std::nullopt},
             {"objects/0/uv_seams.f32", std::nullopt}});
    const io::ProjectReadResult read = io::loadProject(old.path());
    INFO(read.error);
    REQUIRE(read.ok());
    REQUIRE(read.project->scene.objects.size() == 2);
    CHECK(read.project->scene.objects[0].uvControls.empty());
    CHECK(sameUvs(read.project->scene.objects[0].mesh.base(), scene.objects[0].mesh.base()));
    CHECK(read.project->warnings.empty());
}

TEST_CASE("A UV control mask of the wrong size is refused", "[io][project][uv]") {
    const Scene scene = unwrappedScene();
    TempFile file("cumadh_project_uv_bad", ".cumadh");
    REQUIRE(io::saveProject(file.path(), io::ProjectSave{&scene, makeSettings(), {}}).ok());
    TempFile bad("cumadh_project_uv_bad2", ".cumadh");
    const std::vector<float> wrong(3, 1.0f);
    rewrite(file.path(), bad.path(), {{"objects/0/uv_seams.f32", io::encodeMaskBlob(wrong)}});
    requireRefused(bad.path(), "uv_seams.f32");
}

TEST_CASE("The UV control masks count against the memory budget of the open", "[io][project][uv][limits]") {
    // The smallest CPU budget each file opens with, found by bisection: all three masks are
    // kept with the object, so they must raise it by at least their size (M5 review: they
    // were read without being held, unlike guide curves).
    const auto smallestBudget = [](const std::filesystem::path& path) {
        uint64_t refused = 0;
        uint64_t opened = uint64_t{4} << 30;
        while (opened - refused > 1) {
            const uint64_t middle = refused + (opened - refused) / 2;
            io::ProjectControl control;
            control.budget = MemoryBudget{middle, 0};
            (io::loadProject(path, control).ok() ? opened : refused) = middle;
        }
        return opened;
    };
    const Scene masked = unwrappedScene();
    Scene plain = unwrappedScene();
    plain.objects[0].uvControls = {};
    TempFile maskedFile("cumadh_project_uv_budget_masked", ".cumadh");
    TempFile plainFile("cumadh_project_uv_budget_plain", ".cumadh");
    REQUIRE(io::saveProject(maskedFile.path(), io::ProjectSave{&masked, makeSettings(), {}}).ok());
    REQUIRE(io::saveProject(plainFile.path(), io::ProjectSave{&plain, makeSettings(), {}}).ok());
    const uint64_t maskBytes = 3 * masked.objects[0].mesh.base().vertexCount() * sizeof(float);
    const uint64_t maskedBudget = smallestBudget(maskedFile.path());
    const uint64_t plainBudget = smallestBudget(plainFile.path());
    INFO("masked " << maskedBudget << ", plain " << plainBudget << ", masks " << maskBytes);
    CHECK(maskedBudget >= plainBudget + maskBytes);
}

TEST_CASE("Auto UV leaves paint layers as they are, and undo restores the UVs they were painted on",
          "[uv][paint][undo]") {
    Scene scene = makeScene();
    MultiresMesh& mesh = scene.objects[0].mesh;
    const std::unique_ptr<paint::PaintDocument> paint = makePaint();
    const std::unique_ptr<paint::PaintDocument> untouched = makePaint();
    const std::vector<Vec2> painted = mesh.base().uvs;
    const uv::UnwrapResult result = uv::unwrap(mesh.base(), {}, uv::UnwrapOptions{});
    REQUIRE(result.ok());
    uv::AutoUvCommand command(mesh, result.uvs);
    REQUIRE(command.redo());
    CHECK_FALSE(sameBits(mesh.base().uvs, painted));
    requireSamePaint(*paint, *untouched); // kept, not transferred (ADR-025)
    command.undo();
    CHECK(sameBits(mesh.base().uvs, painted));
    requireSamePaint(*paint, *untouched);
}
