// Display vertices for meshes with UVs (render/display_vertices.h, ADR-018): seams split
// vertices, extras follow the slots in source order, and patches reach the extras.

#include "bake/tangent_space.h"
#include "core/bvh/vertex_patch.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"
#include "core/mesh/primitives.h"
#include "core/mesh/tangents.h"
#include "core/mesh/triangulate.h"
#include "render/display_vertices.h"
#include "render/gpu_mesh.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <set>

using cumadh::Mesh;
using cumadh::Vec2;
using cumadh::Vec3;
using cumadh::Vec4;
using namespace cumadh::render;

namespace {

// A cube whose six sides are separate UV islands (each side the unit square, laid out
// in a row), so each corner vertex has three UVs.
Mesh islandCube() {
    Mesh cube = cumadh::makeQuadSphere(1);
    for (uint32_t f = 0; f < cube.faceCount(); ++f) {
        const Vec2 corners[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
        for (const Vec2 uv : corners) {
            cube.uvs.push_back({uv.x + static_cast<float>(f) * 1.25f, uv.y});
        }
    }
    return cube;
}

// The vertex each display vertex shows, in the mesh's own order (no BVH).
uint32_t vertexOf(const DisplayVertices& display, uint32_t d) {
    return d < display.baseCount ? d : display.extraSource[d - display.baseCount];
}

} // namespace

TEST_CASE("Display vertices: without UVs the triangles index the vertices", "[render][display]") {
    Mesh sphere = cumadh::makeQuadSphere(3);
    const DisplayVertices display = buildDisplayVertices(sphere, nullptr, {});
    CHECK(display.extraSource.empty());
    CHECK(display.uvs.empty());
    CHECK(display.tangents.empty());
    CHECK(display.triangles == cumadh::triangulateFaces(sphere));
}

TEST_CASE("Display vertices: every corner shows its own vertex and UV", "[render][display]") {
    const Mesh cube = islandCube();
    const std::vector<Vec4> tangents =
        cumadh::bake::MikkTangentGenerator().cornerTangents(cube, cumadh::computeVertexNormals(cube));
    const DisplayVertices display = buildDisplayVertices(cube, nullptr, tangents);
    // 8 vertices, each on three islands: 24 display vertices.
    CHECK(display.baseCount == 8);
    CHECK(display.count() == 24);
    CHECK(std::is_sorted(display.extraSource.begin(), display.extraSource.end()));
    REQUIRE(display.uvs.size() == display.count());
    REQUIRE(display.tangents.size() == display.count());
    // The fan triangles of each face, corner by corner.
    std::size_t t = 0;
    for (uint32_t f = 0; f < cube.faceCount(); ++f) {
        const cumadh::Face& face = cube.faces[f];
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            const uint32_t corners[3] = {face.firstCorner, face.firstCorner + i, face.firstCorner + i + 1};
            for (const uint32_t corner : corners) {
                const uint32_t d = display.triangles[t++];
                CHECK(vertexOf(display, d) == cube.corners[corner]);
                CHECK(display.uvs[d] == cube.uvs[corner]);
                const Vec4 a = display.tangents[d];
                const Vec4 b = tangents[corner];
                CHECK(a.x * b.x + a.y * b.y + a.z * b.z > 0.99999f); // the one corner's, renormalised
                CHECK(a.w == b.w);
            }
        }
    }
    CHECK(t == display.triangles.size());
}

TEST_CASE("Display vertices: mirrored corners with one UV are split by handedness", "[render][display]") {
    // Two triangles sharing an edge, both mapped onto the same UV triangle: the second is
    // mirrored, so the shared vertices need a display vertex per handedness.
    Mesh mesh;
    mesh.positions = {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}};
    mesh.addFace({0, 1, 2});
    mesh.addFace({1, 3, 2});
    mesh.uvs = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 1.0f}};
    const std::vector<Vec4> tangents =
        cumadh::bake::MikkTangentGenerator().cornerTangents(mesh, cumadh::computeVertexNormals(mesh));
    CHECK(tangents[0].w == 1.0f);
    CHECK(tangents[3].w == -1.0f);
    const DisplayVertices display = buildDisplayVertices(mesh, nullptr, tangents);
    // Vertex 1 has UV (1, 0) in both faces but opposite handedness; vertex 2 likewise.
    CHECK(display.count() == 6);
}

TEST_CASE("Display vertices: a patch of slots also moves their extras", "[render][display]") {
    const Mesh cube = islandCube();
    const DisplayVertices display = buildDisplayVertices(cube, nullptr, {});
    REQUIRE(display.extraSource.size() == 16);
    // A patch of slots 2..5 (two ranges, as two leaves would give).
    cumadh::VertexPatch patch;
    patch.orderId = 1;
    patch.ranges = {{0, 2, 2, 0}, {1, 4, 2, 2}};
    for (uint32_t i = 0; i < 4; ++i) {
        patch.positions.push_back({10.0f + i, 0.0f, 0.0f});
        patch.normals.push_back({0.0f, 0.0f, 1.0f + i});
        patch.freeze.push_back(0.25f * i);
    }
    const ExtraPatch extras = extraPatch(display.extraSource, patch);
    // Every extra whose source is a patched slot, once, with that slot's data.
    std::set<uint32_t> patched;
    for (const ExtraPatch::Run& run : extras.runs) {
        for (uint32_t k = 0; k < run.count; ++k) {
            const uint32_t extra = run.firstExtra + k;
            const uint32_t source = display.extraSource[extra];
            CHECK(source >= 2);
            CHECK(source < 6);
            CHECK(patched.insert(extra).second);
            const uint32_t at = source - 2; // the slot's place in the patch data
            CHECK(extras.positions[run.offset + k] == patch.positions[at]);
            CHECK(extras.normals[run.offset + k] == patch.normals[at]);
            CHECK(extras.freeze[run.offset + k] == patch.freeze[at]);
        }
    }
    std::size_t expected = 0;
    for (const uint32_t source : display.extraSource) {
        expected += source >= 2 && source < 6 ? 1 : 0;
    }
    CHECK(patched.size() == expected);
    CHECK(expected == 8); // two extras for each of the four corners
    CHECK(extraPatch({}, patch).runs.empty());
}

TEST_CASE("Display vertices: a mesh's patch writes reach its extras", "[render][display]") {
    // GpuMesh::patchWrites only computes destinations and data: its buffers can stay empty.
    const Mesh cube = islandCube();
    const DisplayVertices display = buildDisplayVertices(cube, nullptr, {});
    GpuMesh mesh;
    mesh.vertexCount = display.baseCount;
    mesh.orderId = 7;
    mesh.extraSource = display.extraSource;
    cumadh::VertexPatch patch;
    patch.orderId = 7;
    patch.ranges = {{0, 3, 2, 0}};
    patch.positions = {{1.0f, 2.0f, 3.0f}, {4.0f, 5.0f, 6.0f}};
    patch.normals = {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
    patch.freeze = {0.5f, 1.0f};
    std::vector<cumadh::gpu::BufferWrite> writes;
    std::deque<ExtraPatch> extras;
    REQUIRE(mesh.patchWrites(patch, writes, extras));
    // Per buffer: the slots, then their extras (slots 3 and 4 have two each).
    REQUIRE(writes.size() == 6);
    const auto extraOffset = [&](const cumadh::gpu::Buffer* buffer, std::size_t element) {
        for (const cumadh::gpu::BufferWrite& write : writes) {
            if (write.destination == buffer && write.offset >= VkDeviceSize{display.baseCount} * element) {
                return write;
            }
        }
        return cumadh::gpu::BufferWrite{};
    };
    const cumadh::gpu::BufferWrite positions = extraOffset(&mesh.positions, sizeof(Vec3));
    const cumadh::gpu::BufferWrite freeze = extraOffset(&mesh.freeze, sizeof(float));
    REQUIRE(positions.data.size() == 4 * sizeof(Vec3));
    REQUIRE(freeze.data.size() == 4 * sizeof(float));
    const auto first = static_cast<std::size_t>(
        std::lower_bound(display.extraSource.begin(), display.extraSource.end(), 3u) -
        display.extraSource.begin());
    CHECK(positions.offset == (display.baseCount + first) * sizeof(Vec3));
    std::vector<Vec3> written(4);
    std::memcpy(written.data(), positions.data.data(), positions.data.size());
    for (std::size_t k = 0; k < 4; ++k) {
        CHECK(written[k] == patch.positions[display.extraSource[first + k] - 3]);
    }
    patch.orderId = 8; // another level's order: refused
    writes.clear();
    CHECK_FALSE(mesh.patchWrites(patch, writes, extras));
    CHECK(writes.empty());
}
