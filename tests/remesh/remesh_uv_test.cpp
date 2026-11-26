// A remesh followed by Auto UV (src/remesh with src/uv; ADR-024, ADR-025): the UVs the new
// mesh gets must never pass for the old mesh's in a cache of UV-derived data (paint's UV
// coverage, app/paint_stroke_job.cpp, keyed on MultiresMesh::uvGeneration).

#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/undo/undo_stack.h"
#include "remesh/remesh.h"
#include "remesh/remesh_command.h"
#include "uv/unwrap.h"
#include "uv/uv_commands.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <utility>

using namespace cumadh;

TEST_CASE("A remeshed mesh given Auto UVs has a UV generation no earlier mesh had", "[remesh][uv]") {
    MultiresMesh mesh(makeQuadSphere(6));
    UndoStack history;
    const uv::UnwrapResult first = uv::unwrap(mesh.base(), {}, uv::UnwrapOptions{});
    REQUIRE(first.ok());
    REQUIRE(history.execute(std::make_unique<uv::AutoUvCommand>(mesh, first.uvs)));
    // Paint's coverage of these UVs is cached under this value.
    const uint64_t painted = mesh.uvGeneration();

    remesh::RemeshOptions options;
    options.targetFaces = 150;
    options.levels = 1;
    remesh::ReprojectSettings levels;
    levels.levels = 1;
    remesh::RemeshResult remeshed =
        remesh::remeshSurface(remesh::takeSource(mesh, remesh::kHighestLevel), options, levels, {});
    REQUIRE(remeshed.ok);
    REQUIRE(history.execute(std::make_unique<remesh::RemeshCommand>(mesh, std::move(*remeshed.mesh))));
    CHECK(mesh.uvGeneration() != painted);

    // The new mesh's first Auto UV: with a counter per mesh it came to the same value as
    // the old mesh's first, and paint reused the old mesh's coverage.
    const uv::UnwrapResult second = uv::unwrap(mesh.base(), {}, uv::UnwrapOptions{});
    REQUIRE(second.ok());
    REQUIRE(history.execute(std::make_unique<uv::AutoUvCommand>(mesh, second.uvs)));
    const uint64_t repainted = mesh.uvGeneration();
    CHECK(repainted != painted);

    // Back through both: the old mesh comes back with its own UVs and their value.
    REQUIRE(history.undo());
    CHECK(mesh.uvGeneration() != repainted);
    CHECK(mesh.uvGeneration() != painted);
    REQUIRE(history.undo());
    CHECK(mesh.uvGeneration() == painted);
}

TEST_CASE("A copy of a multires mesh gets a UV generation of its own", "[multires][uv]") {
    const MultiresMesh mesh(makeQuadSphere(2));
    const MultiresMesh copy(mesh);
    CHECK(copy.uvGeneration() != mesh.uvGeneration());
    CHECK(MultiresMesh(makeQuadSphere(2)).uvGeneration() != MultiresMesh(makeQuadSphere(2)).uvGeneration());
}
