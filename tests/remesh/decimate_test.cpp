// Quadric decimation (src/remesh/decimate.h; PRD M5 "Decimation (quadric) for export";
// ADR-024 amendment): the target is reached, the surface stays closed and manifold,
// borders, UV seams and the frozen region's border stay where they were, the error is
// bounded, and the same input gives the same bits.

#include "core/math/bounds.h"
#include "core/mesh/primitives.h"
#include "remesh/decimate.h"
#include "remesh_test_meshes.h"
#include "remesh_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

using DirectedEdge = std::pair<uint32_t, uint32_t>;

// Each directed edge of every triangle, with how often it occurs.
std::map<DirectedEdge, int> directedEdges(const Mesh& mesh) {
    std::map<DirectedEdge, int> edges;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const auto v = mesh.faceVertices(f);
        for (std::size_t k = 0; k < v.size(); ++k) {
            ++edges[{v[k], v[(k + 1) % v.size()]}];
        }
    }
    return edges;
}

// Closed and manifold with consistent winding: every directed edge once, and its reverse once.
bool closedManifold(const Mesh& mesh) {
    const std::map<DirectedEdge, int> edges = directedEdges(mesh);
    for (const auto& [edge, count] : edges) {
        const auto reverse = edges.find({edge.second, edge.first});
        if (count != 1 || reverse == edges.end() || reverse->second != 1) {
            return false;
        }
    }
    return true;
}

// Input vertices on an open border (an edge whose reverse no triangle has).
std::set<uint32_t> borderVertices(const Mesh& mesh) {
    const std::map<DirectedEdge, int> edges = directedEdges(mesh);
    std::set<uint32_t> out;
    for (const auto& [edge, count] : edges) {
        if (!edges.contains({edge.second, edge.first})) {
            out.insert(edge.first);
            out.insert(edge.second);
        }
    }
    return out;
}

// A wavy n x n grid over [-1, 1]^2: an open surface with a square border.
Mesh wavyGrid(uint32_t n) {
    Mesh mesh;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(n);
            const float y = -1.0f + 2.0f * static_cast<float>(j) / static_cast<float>(n);
            mesh.positions.push_back({x, y, 0.1f * std::sin(3.0f * x) * std::cos(2.0f * y)});
        }
    }
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t a = j * (n + 1) + i;
            mesh.addFace({a, a + 1, a + n + 2, a + n + 1});
        }
    }
    return mesh;
}

// A quad sphere with one UV chart per cube side (each face's corners projected on the
// plane of its dominant axis): seams along the cube's twelve edges.
Mesh sphereWithCubeCharts(uint32_t n) {
    Mesh mesh = makeQuadSphere(n);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        Vec3 centre{};
        for (const uint32_t v : mesh.faceVertices(f)) {
            centre += mesh.positions[v];
        }
        const Vec3 a{std::abs(centre.x), std::abs(centre.y), std::abs(centre.z)};
        const int axis = a.x >= a.y && a.x >= a.z ? 0 : a.y >= a.z ? 1 : 2;
        const float sign = (axis == 0 ? centre.x : axis == 1 ? centre.y : centre.z) > 0.0f ? 1.0f : 0.0f;
        for (const uint32_t v : mesh.faceVertices(f)) {
            const Vec3 p = mesh.positions[v];
            const Vec2 uv = axis == 0 ? Vec2{p.y, p.z} : axis == 1 ? Vec2{p.x, p.z} : Vec2{p.x, p.y};
            // Each side in its own place in UV space, so no two charts share a UV.
            mesh.uvs.push_back({uv.x + 3.0f * static_cast<float>(axis), uv.y + 3.0f * sign});
        }
    }
    return mesh;
}

bool sameBits(const Mesh& a, const Mesh& b) {
    return a.positions.size() == b.positions.size() && a.corners == b.corners && a.faces == b.faces &&
           std::memcmp(a.positions.data(), b.positions.data(), a.positions.size() * sizeof(Vec3)) == 0;
}

} // namespace

TEST_CASE("Decimation reaches a target count or ratio and keeps a closed surface manifold",
          "[remesh][decimate]") {
    const Mesh scan = remesh_test::makeScanLikeMesh(20000);
    REQUIRE(closedManifold(scan));
    DecimateOptions options;
    options.targetTriangles = 2000;
    const DecimateResult result = decimate(scan, options);
    REQUIRE(result.ok);
    CHECK(result.inputTriangles == scan.faceCount());
    CHECK(result.mesh.faceCount() <= 2000);
    CHECK(result.mesh.faceCount() >= 1998); // a collapse removes one or two triangles
    CHECK_FALSE(result.stoppedByConstraints);
    CHECK(closedManifold(result.mesh));
    // Same genus: V - E + F = 2 for a sphere (E = 3F / 2 when closed).
    CHECK(2 * static_cast<int64_t>(result.mesh.vertexCount()) -
              static_cast<int64_t>(result.mesh.faceCount()) ==
          4);
    // Every vertex is an input vertex, unmoved.
    REQUIRE(result.sourceVertex.size() == result.mesh.vertexCount());
    for (uint32_t v = 0; v < result.mesh.vertexCount(); ++v) {
        CHECK(std::memcmp(&result.mesh.positions[v], &scan.positions[result.sourceVertex[v]], sizeof(Vec3)) ==
              0);
    }

    DecimateOptions half;
    half.ratio = 0.25f;
    const DecimateResult quarter = decimate(scan, half);
    REQUIRE(quarter.ok);
    CHECK(quarter.mesh.faceCount() <= scan.faceCount() / 4);
    CHECK(quarter.mesh.faceCount() + 2 >= scan.faceCount() / 4);
}

TEST_CASE("Decimation keeps the surface close and stops at an error limit", "[remesh][decimate]") {
    const Mesh scan = remesh_test::makeScanLikeMesh(12000);
    const double diagonal = length(boundsOf(scan.positions).size());
    DecimateOptions options;
    options.targetTriangles = 3000;
    const DecimateResult result = decimate(scan, options);
    REQUIRE(result.ok);
    const remesh_test::Deviation d = remesh_test::twoSidedDeviation(result.mesh, scan);
    // A quarter of the triangles of a surface with relief at three scales stays within
    // half a percent of its diagonal; the reported error bounds the planes' mean distance.
    CHECK(d.max < 0.005 * diagonal);
    CHECK(result.largestError > 0.0);
    CHECK(result.largestError < 0.005 * diagonal);

    DecimateOptions limited = options;
    limited.targetTriangles = 100;
    limited.maxError = static_cast<float>(0.0005 * diagonal);
    const DecimateResult stopped = decimate(scan, limited);
    REQUIRE(stopped.ok);
    CHECK(stopped.mesh.faceCount() > 100);
    CHECK(stopped.largestError <= limited.maxError);
    CHECK(remesh_test::twoSidedDeviation(stopped.mesh, scan).max < d.max);
}

TEST_CASE("Decimation keeps open borders on the border and their corners", "[remesh][decimate]") {
    const Mesh grid = wavyGrid(40); // 3 200 triangles
    const std::set<uint32_t> border = borderVertices(grid);
    DecimateOptions options;
    options.targetTriangles = 400;
    const DecimateResult result = decimate(grid, options);
    REQUIRE(result.ok);
    CHECK(result.mesh.faceCount() <= 400);
    const std::set<uint32_t> after = borderVertices(result.mesh);
    REQUIRE_FALSE(after.empty());
    for (const uint32_t v : after) {
        // On the border before, and still on the square's edge exactly.
        CHECK(border.contains(result.sourceVertex[v]));
        const Vec3 p = result.mesh.positions[v];
        CHECK((std::abs(p.x) == 1.0f || std::abs(p.y) == 1.0f));
    }
    // The four corners (where the border turns) are kept.
    std::set<uint32_t> kept(result.sourceVertex.begin(), result.sourceVertex.end());
    for (const uint32_t corner : {0u, 40u, 41u * 40u, 41u * 41u - 1u}) {
        CHECK(kept.contains(corner));
    }
    // Every border edge of the result lies along one side of the square.
    const std::map<DirectedEdge, int> edges = directedEdges(result.mesh);
    for (const auto& [edge, count] : edges) {
        if (!edges.contains({edge.second, edge.first})) {
            const Vec3 a = result.mesh.positions[edge.first];
            const Vec3 b = result.mesh.positions[edge.second];
            CHECK(((a.x == b.x && std::abs(a.x) == 1.0f) || (a.y == b.y && std::abs(a.y) == 1.0f)));
        }
    }
}

TEST_CASE("Decimation keeps UV seams and takes every UV from its own chart", "[remesh][decimate]") {
    const Mesh sphere = sphereWithCubeCharts(16); // 3 072 triangles, six charts
    std::set<std::tuple<uint32_t, float, float>> corners;
    for (std::size_t c = 0; c < sphere.corners.size(); ++c) {
        corners.insert({sphere.corners[c], sphere.uvs[c].x, sphere.uvs[c].y});
    }
    DecimateOptions options;
    options.ratio = 0.2f;
    const DecimateResult result = decimate(sphere, options);
    REQUIRE(result.ok);
    REQUIRE(result.mesh.uvs.size() == result.mesh.corners.size());
    CHECK(closedManifold(result.mesh));
    CHECK(result.mesh.faceCount() <= triangleCount(sphere) * 2 / 10 + 1);
    // Every corner's UV is one its vertex had in the input: nothing interpolated, no UV
    // carried across a seam.
    for (std::size_t c = 0; c < result.mesh.corners.size(); ++c) {
        const uint32_t source = result.sourceVertex[result.mesh.corners[c]];
        CHECK(corners.contains({source, result.mesh.uvs[c].x, result.mesh.uvs[c].y}));
    }
    // Each triangle lies in one chart, and its UVs keep the surface's winding.
    for (uint32_t f = 0; f < result.mesh.faceCount(); ++f) {
        const Vec2 a = result.mesh.uvs[3 * f];
        const Vec2 b = result.mesh.uvs[3 * f + 1];
        const Vec2 c = result.mesh.uvs[3 * f + 2];
        const auto chart = [](Vec2 uv) { return std::pair{std::floor((uv.x + 1.5f) / 3.0f), uv.y > 1.5f}; };
        CHECK(chart(a) == chart(b));
        CHECK(chart(b) == chart(c));
    }
    // The cube's eight corners, where three seams meet, stay.
    uint32_t cubeCorners = 0;
    for (const Vec3 p : result.mesh.positions) {
        const float m = std::min({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
        cubeCorners += m > 0.57f ? 1 : 0; // a corner of the cube, on the unit sphere: 1 / sqrt(3)
    }
    CHECK(cubeCorners == 8);
}

TEST_CASE("Decimation can keep the frozen region's border", "[remesh][decimate]") {
    Mesh scan = remesh_test::makeScanLikeMesh(12000);
    scan.freeze.resize(scan.vertexCount());
    for (uint32_t v = 0; v < scan.vertexCount(); ++v) {
        scan.freeze[v] = scan.positions[v].y > 0.3f ? 1.0f : 0.0f;
    }
    const auto crossings = [](const Mesh& mesh, const std::vector<float>& freeze) {
        std::set<std::pair<uint32_t, uint32_t>> out;
        for (const auto& [edge, count] : directedEdges(mesh)) {
            if ((freeze[edge.first] >= 0.5f) != (freeze[edge.second] >= 0.5f)) {
                out.insert(std::minmax(edge.first, edge.second));
            }
        }
        return out;
    };
    std::set<uint32_t> borderBefore;
    for (const auto& [a, b] : crossings(scan, scan.freeze)) {
        borderBefore.insert(a);
        borderBefore.insert(b);
    }
    DecimateOptions options;
    options.targetTriangles = 2000;
    options.keepFreezeBorder = true;
    const DecimateResult result = decimate(scan, options);
    REQUIRE(result.ok);
    REQUIRE(result.mesh.freeze.size() == result.mesh.vertexCount());
    const auto after = crossings(result.mesh, result.mesh.freeze);
    REQUIRE_FALSE(after.empty());
    for (const auto& [a, b] : after) {
        CHECK(borderBefore.contains(result.sourceVertex[a]));
        CHECK(borderBefore.contains(result.sourceVertex[b]));
    }
    for (uint32_t v = 0; v < result.mesh.vertexCount(); ++v) {
        CHECK(result.mesh.freeze[v] == scan.freeze[result.sourceVertex[v]]);
    }
}

TEST_CASE("Decimation gives the same bits every time and can be cancelled", "[remesh][decimate]") {
    const Mesh scan = remesh_test::makeScanLikeMesh(8000);
    DecimateOptions options;
    options.ratio = 0.3f;
    const DecimateResult a = decimate(scan, options);
    const DecimateResult b = decimate(scan, options);
    REQUIRE(a.ok);
    REQUIRE(b.ok);
    CHECK(sameBits(a.mesh, b.mesh));
    CHECK(a.sourceVertex == b.sourceVertex);

    std::atomic<bool> cancel{true};
    options.cancel = &cancel;
    const DecimateResult cancelled = decimate(scan, options);
    CHECK(cancelled.cancelled);
    CHECK_FALSE(cancelled.ok);
}

TEST_CASE("Decimation leaves a non-manifold edge's vertices alone", "[remesh][decimate]") {
    // Three fins sharing the edge 0-1, each fin a fan of triangles.
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {0, 0, 1}};
    for (int fin = 0; fin < 3; ++fin) {
        const float angle = 2.0943951f * static_cast<float>(fin);
        const uint32_t base = mesh.vertexCount();
        for (int k = 0; k < 4; ++k) {
            const float r = 0.5f + 0.25f * static_cast<float>(k);
            mesh.positions.push_back(
                {r * std::cos(angle), r * std::sin(angle), 0.25f * static_cast<float>(k)});
        }
        mesh.addFace({0, 1, base});
        for (uint32_t k = 0; k + 1 < 4; ++k) {
            mesh.addFace({1, base + k + 1, base + k});
        }
    }
    DecimateOptions options;
    options.targetTriangles = 1;
    const DecimateResult result = decimate(mesh, options);
    REQUIRE(result.ok);
    CHECK(result.stoppedByConstraints);
    std::set<uint32_t> kept(result.sourceVertex.begin(), result.sourceVertex.end());
    CHECK(kept.contains(0));
    CHECK(kept.contains(1));
}
