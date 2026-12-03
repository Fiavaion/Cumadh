// Reprojection, the remesh as one undo step, and a remeshed object in a project file
// (src/remesh/reproject.h, remesh_command.h; PRD M5 "Reprojected detail after remesh
// differs from source by < 0.2 % bbox diagonal"; ADR-010, ADR-020, ADR-024).

#include "../core/undo/undo_test_support.h"
#include "../io/temp_file.h"
#include "core/math/bounds.h"
#include "core/mesh/primitives.h"
#include "core/undo/layer_commands.h"
#include "core/undo/undo_stack.h"
#include "io/project/project.h"
#include "remesh/remesh.h"
#include "remesh/remesh_command.h"
#include "remesh_test_meshes.h"
#include "remesh_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <random>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

// A sculpted multires sphere: two levels of random detail, a visible layer at half
// opacity on the top level, a hidden one, and a frozen patch.
MultiresMesh makeSculpted() {
    MultiresMesh mesh(makeQuadSphere(8));
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    std::mt19937 random(5);
    std::uniform_real_distribution<float> offset(-0.01f, 0.01f);
    const auto sculpt = [&](std::size_t level, uint32_t layer) {
        const Mesh& m = mesh.level(level);
        std::vector<uint32_t> vertices;
        std::vector<Vec3> positions;
        for (uint32_t v = 0; v < m.vertexCount(); v += 3) {
            vertices.push_back(v);
            positions.push_back(m.positions[v] + Vec3{offset(random), offset(random), offset(random)});
        }
        REQUIRE(mesh.setPositions(level, vertices, positions, layer));
    };
    sculpt(2, kBaseDetail);
    AddLayerCommand visible(mesh, 2, "Visible");
    REQUIRE(visible.redo());
    sculpt(2, visible.id());
    REQUIRE(LayerPropertyCommand::opacity(mesh, 2, visible.id(), 0.5f)->redo());
    AddLayerCommand hidden(mesh, 2, "Hidden");
    REQUIRE(hidden.redo());
    sculpt(2, hidden.id());
    REQUIRE(LayerPropertyCommand::visible(mesh, 2, hidden.id(), false)->redo());
    std::vector<uint32_t> frozen;
    std::vector<float> values;
    for (uint32_t v = 0; v < mesh.level(2).vertexCount(); ++v) {
        if (mesh.level(2).positions[v].z > 0.5f) {
            frozen.push_back(v);
            values.push_back(1.0f);
        }
    }
    REQUIRE(mesh.setFreeze(2, frozen, values));
    REQUIRE(mesh.setActiveLevel(2));
    return mesh;
}

} // namespace

TEST_CASE("Reprojected detail differs from the source by less than 0.2 % of the diagonal", "[remesh]") {
    RemeshSource source;
    source.surface = remesh_test::makeScanLikeMesh(60000);
    RemeshOptions options;
    options.targetFaces = 1500;
    const RemeshResult result = remeshSurface(source, options, {}, {});
    INFO(result.error);
    REQUIRE(result.ok);
    // QuadriFlow solved on a decimated copy (pre-coarsening, ADR-024 amendment: 60 k
    // triangles is over 10 per target quad); the detail below is measured
    // against the full source, which reprojection samples.
    CHECK(result.report.coarsenedTriangles == 10 * 1500);
    const MultiresMesh& mesh = *result.mesh;
    // Automatic levels: the top level has at least the source's faces (30 k quads' worth).
    CHECK(result.report.levels == result.report.wantedLevels);
    CHECK(mesh.level(mesh.highestLevel()).faceCount() >= 30000);
    CHECK(mesh.activeLevel() == mesh.highestLevel());
    CHECK(result.report.nearestFallbacks * 100 < result.report.samples); // rays find the surface

    const double diagonal = length(boundsOf(source.surface.positions).size());
    const remesh_test::Deviation reprojected =
        remesh_test::twoSidedDeviation(mesh.level(mesh.highestLevel()), source.surface);
    INFO("reprojected: max " << 100.0 * reprojected.max / diagonal << " %, mean "
                             << 100.0 * reprojected.mean / diagonal << " % of the diagonal");
    CHECK(reprojected.max < 0.002 * diagonal);

    // The detail is what makes it pass: the same levels without it miss the 0.2 % (by less
    // than before rework R3: the base cage is fitted, so its smooth surface lies near the
    // source's).
    MultiresMesh smooth(Mesh(mesh.base()));
    for (std::size_t k = 0; k < mesh.highestLevel(); ++k) {
        REQUIRE(smooth.addLevel().status == AddLevelStatus::Added);
    }
    const remesh_test::Deviation unprojected =
        remesh_test::twoSidedDeviation(smooth.level(smooth.highestLevel()), source.surface);
    INFO("without detail: max " << 100.0 * unprojected.max / diagonal << " % of the diagonal");
    CHECK(unprojected.max > 0.002 * diagonal);
}

TEST_CASE("A remesh is one undo step, bit for bit both ways", "[remesh]") {
    MultiresMesh mesh = makeSculpted();
    const MultiresMesh before = mesh;
    RemeshOptions options;
    options.targetFaces = 300;
    options.levels = 2;
    const RemeshResult result = remeshSurface(takeSource(mesh, kHighestLevel), options, {}, {});
    INFO(result.error);
    REQUIRE(result.ok);
    const MultiresMesh after = *result.mesh;

    UndoStack history;
    auto command = std::make_unique<RemeshCommand>(mesh, std::move(*result.mesh));
    RemeshCommand* step = command.get();
    REQUIRE(history.execute(std::move(command)));
    CHECK(step->applied());
    undo_test::requireSameRaw(mesh, after);
    // The history holds the old mesh while the new one is shown.
    CHECK(step->byteSize() >= before.allocatedBytes());
    std::vector<MeshChange> changes;
    step->collectChanges(changes);
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].topology);
    CHECK(changes[0].mesh == &mesh);

    for (int round = 0; round < 2; ++round) {
        REQUIRE(history.undo());
        CHECK_FALSE(step->applied());
        undo_test::requireSameRaw(mesh, before);
        REQUIRE(history.redo());
        undo_test::requireSameRaw(mesh, after);
    }
    // The new mesh has no layers and no UVs; the old one's are back after undo.
    for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
        CHECK(mesh.layers(k).layers.empty());
    }
    CHECK(mesh.base().uvs.empty());
}

TEST_CASE("The remesh source is the level's final surface, visible layers included", "[remesh]") {
    const MultiresMesh mesh = makeSculpted();
    const RemeshSource source = takeSource(mesh, kHighestLevel);
    CHECK(source.level == 2);
    CHECK(undo_test::sameBits(source.surface.positions, mesh.level(2).positions));
    CHECK(source.surface.corners == mesh.level(2).corners);
    CHECK(undo_test::sameBits(source.surface.freeze, mesh.level(2).freeze));
    const RemeshSource lower = takeSource(mesh, 1);
    CHECK(lower.level == 1);
    CHECK(lower.surface.vertexCount() == mesh.level(1).vertexCount());
}

TEST_CASE("Cancelling a remesh returns no mesh, in either part", "[remesh]") {
    RemeshSource source;
    source.surface = remesh_test::makeScanLikeMesh(20000);
    RemeshOptions options;
    options.targetFaces = 500;
    options.levels = 2;
    for (const double at : {0.1, 0.7}) {
        INFO("cancelled at " << at);
        std::atomic<bool> cancel = false;
        RemeshControl control;
        control.cancel = &cancel;
        control.progress = [&](double fraction) {
            if (fraction >= at) {
                cancel = true;
            }
        };
        const RemeshResult result = remeshSurface(source, options, {}, control);
        CHECK(result.cancelled);
        CHECK_FALSE(result.ok);
        CHECK_FALSE(result.mesh.has_value());
    }
}

TEST_CASE("Reprojection stops at the memory budget", "[remesh]") {
    RemeshSource source;
    source.surface = remesh_test::makeScanLikeMesh(20000);
    RemeshOptions options;
    options.targetFaces = 500;
    options.levels = 6; // 2 M faces at the top: far over the budget
    ReprojectSettings levels;
    // Room for QuadriFlow (the remesh is refused without it) and 8 MB more: after QuadriFlow
    // has freed its memory, room for the first few levels of 500 quads, not all six.
    levels.budget.cpuBytes = estimateRemeshBytes(source.surface, options) + (8u << 20);
    const RemeshResult result = remeshSurface(source, options, levels, {});
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(result.report.limitedByMemory);
    CHECK(result.report.levels < 6);
    CHECK(result.mesh->highestLevel() == result.report.levels);
}

TEST_CASE("A remesh target the memory budget cannot hold is refused before QuadriFlow", "[remesh]") {
    // TD-021: QuadriFlow's own peak grows with the target (tens of kB a quad), outside the
    // reprojection's level guard.
    RemeshSource source;
    source.surface = remesh_test::makeScanLikeMesh(4000);
    RemeshOptions options;
    options.targetFaces = 200;
    const uint64_t small = estimateRemeshBytes(source.surface, options);
    options.targetFaces = 2'000'000; // the Remesh dialog's maximum
    const uint64_t huge = estimateRemeshBytes(source.surface, options);
    CHECK(huge > 50ull * 1000 * 1000 * 1000); // ~90 GB: no lab machine holds it
    CHECK(small < 64u << 20);

    ReprojectSettings levels;
    levels.budget.cpuBytes = 1ull << 30; // 1 GiB
    levels.heldElsewhere = 100u << 20;
    const auto start = std::chrono::steady_clock::now();
    const RemeshResult refused = remeshSurface(source, options, levels, {});
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    INFO(refused.error);
    CHECK_FALSE(refused.ok);
    CHECK_FALSE(refused.mesh.has_value());
    CHECK(refused.error.find("2000000 quads") != std::string::npos);
    CHECK(refused.error.find("choose fewer target quads") != std::string::npos);
    CHECK(seconds < 1.0); // refused up front, not after QuadriFlow ran

    // A target that fits the same budget runs.
    options.targetFaces = 200;
    options.levels = 1;
    const RemeshResult fits = remeshSurface(source, options, levels, {});
    INFO(fits.error);
    CHECK(fits.ok);
}

TEST_CASE("The largest remesh target a budget holds is the one the core accepts", "[remesh]") {
    // TD-063: the Remesh dialog caps its target with largestRemeshTarget; the core's refusal
    // must agree with it at the boundary.
    RemeshSource source;
    source.surface = remesh_test::makeScanLikeMesh(4000);
    const uint64_t triangles = remeshTriangleCount(source.surface);
    REQUIRE(triangles >= source.surface.faceCount());
    RemeshOptions options;
    CHECK(estimateRemeshBytes(triangles, options) == estimateRemeshBytes(source.surface, options));

    ReprojectSettings levels;
    levels.budget.cpuBytes = 1ull << 30;
    levels.heldElsewhere = 100u << 20;
    const uint64_t available =
        levels.budget.cpuBytes - levels.heldElsewhere - remeshSourceBytes(source.surface);
    const uint32_t largest = largestRemeshTarget(triangles, available, options, 2'000'000);
    INFO("largest " << largest);
    REQUIRE(largest > 1000);
    REQUIRE(largest < 2'000'000);
    options.targetFaces = largest;
    CHECK(estimateRemeshBytes(triangles, options) <= available);
    options.targetFaces = largest + 1;
    CHECK(estimateRemeshBytes(triangles, options) > available);
    // One over is refused up front; the core's guard and the cap agree.
    const RemeshResult refused = remeshSurface(source, options, levels, {});
    CHECK_FALSE(refused.ok);
    CHECK(refused.error.find("choose fewer target quads") != std::string::npos);

    // The ceiling caps a budget that holds more; no room at all gives 0.
    CHECK(largestRemeshTarget(triangles, uint64_t{1} << 50, options, 2'000'000) == 2'000'000);
    CHECK(largestRemeshTarget(triangles, 1u << 20, options, 2'000'000) == 0);
}

TEST_CASE("A remeshed object saves to a project and opens the same", "[remesh][io]") {
    MultiresMesh mesh = makeSculpted();
    RemeshOptions options;
    options.targetFaces = 300;
    options.levels = 2;
    RemeshResult result = remeshSurface(takeSource(mesh, kHighestLevel), options, {}, {});
    INFO(result.error);
    REQUIRE(result.ok);
    RemeshCommand command(mesh, std::move(*result.mesh));
    REQUIRE(command.redo());

    Scene scene;
    scene.objects.push_back(SceneObject{"Remeshed", mesh, true});
    test::TempFile file("cumadh_remesh_project", ".cumadh");
    const io::ProjectSaveResult saved = io::saveProject(file.path(), io::ProjectSave{&scene, {}, {}});
    INFO(saved.error);
    REQUIRE(saved.ok());
    const io::ProjectReadResult loaded = io::loadProject(file.path());
    INFO(loaded.error);
    REQUIRE(loaded.ok());
    CHECK(loaded.project->warnings.empty());
    const MultiresMesh& reopened = loaded.project->scene.objects[0].mesh;
    undo_test::requireSameMesh(mesh, reopened);
    undo_test::requireSameRaw(mesh, reopened);
}
