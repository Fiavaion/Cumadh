// Auto UV's commands and the base-to-level UV rule (src/uv/uv_commands.h,
// MultiresMesh::setBaseUvs, subdivideUvs; CLAUDE.md "All mesh edits go through the undo
// system"; ADR-010, ADR-025).

#include "core/multires/multires_mesh.h"
#include "core/multires/subdivision.h"
#include "core/undo/undo_stack.h"
#include "uv/unwrap.h"
#include "uv/uv_commands.h"
#include "uv_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>

using namespace cumadh;
using namespace cumadh::uv_test;

namespace {

bool sameBits(const std::vector<Vec2>& a, const std::vector<Vec2>& b) {
    return a.size() == b.size() &&
           (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec2)) == 0);
}

std::vector<std::vector<Vec2>> levelUvs(const MultiresMesh& mesh) {
    std::vector<std::vector<Vec2>> all;
    for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
        all.push_back(mesh.level(k).uvs);
    }
    return all;
}

std::vector<std::vector<Vec3>> levelPositions(const MultiresMesh& mesh) {
    std::vector<std::vector<Vec3>> all;
    for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
        all.push_back(mesh.level(k).positions);
    }
    return all;
}

// The head proxy, with its own (asymmetric) UVs, two levels up.
MultiresMesh headWithLevels() {
    MultiresMesh mesh(test::makeHeadProxy(8).mesh);
    for (int i = 0; i < 2; ++i) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
    return mesh;
}

} // namespace

TEST_CASE("subdivideUvs gives the UVs subdivide gives a level", "[uv][multires]") {
    const Mesh head = test::makeHeadProxy(8).mesh;
    const SubdivisionResult level = subdivide(head, head.positions);
    REQUIRE(level.ok());
    std::vector<Vec2> uvs;
    std::string error;
    REQUIRE(subdivideUvs(head, head.uvs, uvs, error));
    CHECK(sameBits(uvs, level.mesh.uvs));
    REQUIRE(subdivideUvs(head, {}, uvs, error));
    CHECK(uvs.empty());
    const std::vector<Vec2> wrongSize(head.uvs.size() - 1);
    CHECK_FALSE(subdivideUvs(head, wrongSize, uvs, error));
}

TEST_CASE("Auto UV is one undoable step: every level's UVs back bit for bit", "[uv][undo]") {
    MultiresMesh mesh = headWithLevels();
    const auto beforeUvs = levelUvs(mesh);
    const auto positions = levelPositions(mesh);
    const uint64_t generation = mesh.uvGeneration();
    const uv::UnwrapResult result = uv::unwrap(mesh.base(), {}, uv::UnwrapOptions{});
    REQUIRE(result.ok());

    UndoStack history;
    REQUIRE(history.execute(std::make_unique<uv::AutoUvCommand>(mesh, result.uvs)));
    CHECK(history.command(0).label() == "Auto UV");
    const auto afterUvs = levelUvs(mesh);
    CHECK(sameBits(afterUvs[0], result.uvs));
    CHECK(mesh.uvGeneration() != generation);
    // Each level's UVs are what subdivision gives from the level below's new ones.
    for (std::size_t k = 1; k < mesh.levelCount(); ++k) {
        std::vector<Vec2> expected;
        std::string error;
        REQUIRE(subdivideUvs(mesh.level(k - 1), afterUvs[k - 1], expected, error));
        CHECK(sameBits(afterUvs[k], expected));
        CHECK_FALSE(sameBits(afterUvs[k], beforeUvs[k]));
    }
    std::vector<MeshChange> changes;
    history.command(0).collectChanges(changes);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].topology); // the display must be uploaded again

    for (int round = 0; round < 2; ++round) {
        REQUIRE(history.undo());
        const auto undone = levelUvs(mesh);
        for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
            INFO("level " << k);
            CHECK(sameBits(undone[k], beforeUvs[k]));
        }
        REQUIRE(history.redo());
        const auto redone = levelUvs(mesh);
        for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
            INFO("level " << k);
            CHECK(sameBits(redone[k], afterUvs[k]));
        }
    }
    // Positions never move.
    const auto positionsAfter = levelPositions(mesh);
    for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
        CHECK(std::memcmp(positionsAfter[k].data(), positions[k].data(),
                          positions[k].size() * sizeof(Vec3)) == 0);
    }
}

TEST_CASE("Auto UV on a mesh without UVs is undone to no UVs; wrong UVs are refused", "[uv][undo]") {
    Mesh plain = test::makeHeadProxy(6).mesh;
    plain.uvs.clear();
    MultiresMesh mesh(std::move(plain));
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    REQUIRE(mesh.level(1).uvs.empty());
    const uv::UnwrapResult result = uv::unwrap(mesh.base(), {}, uv::UnwrapOptions{});
    REQUIRE(result.ok());
    uv::AutoUvCommand command(mesh, result.uvs);
    REQUIRE(command.redo());
    CHECK(mesh.level(1).uvs.size() == mesh.level(1).corners.size());
    command.undo();
    CHECK(mesh.base().uvs.empty());
    CHECK(mesh.level(1).uvs.empty());

    std::vector<Vec2> tooFew(mesh.base().corners.size() - 1);
    uv::AutoUvCommand wrong(mesh, tooFew);
    CHECK_FALSE(wrong.redo());
    CHECK(mesh.base().uvs.empty());
}

TEST_CASE("UV control masks are set and cleared by undoable commands", "[uv][undo]") {
    UvControls controls;
    const std::vector<float> painted = {0.0f, 1.0f, 0.5f};
    UndoStack history;
    REQUIRE(history.execute(
        std::make_unique<uv::UvControlsCommand>(controls, uv::UvMask::Attract, painted, false)));
    CHECK(controls.attract == painted);
    CHECK(history.command(0).label() == "Set UV attract");
    // Setting the same values again changes nothing and is not recorded.
    CHECK_FALSE(history.execute(
        std::make_unique<uv::UvControlsCommand>(controls, uv::UvMask::Attract, painted, false)));
    REQUIRE(history.execute(
        std::make_unique<uv::UvControlsCommand>(controls, uv::UvMask::Attract, std::vector<float>{}, true)));
    CHECK(controls.attract.empty());
    REQUIRE(history.undo());
    CHECK(controls.attract == painted);
    REQUIRE(history.undo());
    CHECK(controls.attract.empty());
    REQUIRE(history.redo());
    CHECK(controls.attract == painted);
    CHECK(controls.protect.empty());
    CHECK(controls.seams.empty());
    REQUIRE(history.execute(
        std::make_unique<uv::UvControlsCommand>(controls, uv::UvMask::Density, painted, false)));
    CHECK(controls.density == painted);
    CHECK(history.command(history.index() - 1).label() == "Set UV density");
    CHECK(controls.attract == painted);
}

TEST_CASE("UV control masks come from the Freeze brush's mask and go back into it", "[uv][undo]") {
    MultiresMesh mesh = headWithLevels();
    const uint32_t baseCount = mesh.base().vertexCount();
    CHECK(uv::maskFromFreeze(mesh, 2).empty()); // nothing frozen yet
    // Freeze every third vertex of level 2: base vertex v is level vertex v.
    std::vector<uint32_t> vertices;
    std::vector<float> values;
    for (uint32_t v = 0; v < mesh.level(2).vertexCount(); v += 3) {
        vertices.push_back(v);
        values.push_back(0.75f);
    }
    REQUIRE(mesh.setFreeze(2, vertices, values));
    const std::vector<float> mask = uv::maskFromFreeze(mesh, 2);
    REQUIRE(mask.size() == baseCount);
    for (uint32_t v = 0; v < baseCount; ++v) {
        CHECK(mask[v] == (v % 3 == 0 ? 0.75f : 0.0f));
    }

    std::unique_ptr<Command> load = uv::loadMaskIntoFreeze(mesh, mask, uv::UvMask::Protect);
    REQUIRE(load != nullptr);
    REQUIRE(load->redo());
    CHECK(load->label() == "Load UV protect into freeze");
    REQUIRE(mesh.base().freeze.size() == baseCount);
    for (uint32_t v = 0; v < baseCount; ++v) {
        CHECK(mesh.base().freeze[v] == mask[v]);
    }
    CHECK(uv::loadMaskIntoFreeze(mesh, mask, uv::UvMask::Protect) == nullptr); // already there
    load->undo();
    for (uint32_t v = 0; v < baseCount; ++v) {
        CHECK(freezeAt(mesh.base(), v) == 0.0f);
    }
}
