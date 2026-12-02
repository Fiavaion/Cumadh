// Auto UV's few-seams method (src/uv/few_seams.h, src/uv/flatten.h; fix request C-004;
// ADR-034): one chart per piece, opened along few seams kept off the face.

#include "core/mesh/normals.h"
#include "io/import.h"
#include "uv/flatten.h"
#include "uv/unwrap.h"
#include "uv/uv_metrics.h"
#include "uv_test_support.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>

using namespace cumadh;
using namespace cumadh::uv_test;
using cumadh::io::importScene;
using cumadh::io::SceneReadResult;

namespace {

Mesh loadAsset(const std::string& relative) {
    const SceneReadResult read = importScene(std::filesystem::path(CUMADH_ASSETS_DIR) / relative);
    REQUIRE(read.scene.objects.size() >= 1);
    return read.scene.objects.front().mesh.active();
}

struct Measured {
    uv::UnwrapResult result;
    uv::OverlapReport overlaps;
    uv::Stretch stretch;
    double seamLength = 0.0;
    double frontSeamLength = 0.0; // seam length where the surface faces +Z (normal z > 0.3)
    double backSeamLength = 0.0;  // and where it faces -Z (normal z < -0.3)
};

Measured measure(const Mesh& mesh, const uv::UnwrapOptions& options, const UvControls& controls = {}) {
    Measured m;
    m.result = uv::unwrap(mesh, controls, options);
    REQUIRE(m.result.ok());
    const Mesh unwrapped = withUvs(mesh, m.result.uvs);
    m.overlaps = uv::findOverlaps(unwrapped);
    m.stretch = uv::measureStretch(unwrapped);
    const Adjacency adjacency = buildAdjacency(unwrapped);
    const std::vector<Vec3> normals = computeVertexNormals(unwrapped);
    for (const Edge& e : uv::uvSeamEdges(unwrapped, adjacency)) {
        const double l = length(mesh.positions[e.v1] - mesh.positions[e.v0]);
        m.seamLength += l;
        const float facing = 0.5f * (normals[e.v0].z + normals[e.v1].z);
        if (facing > 0.3f) {
            m.frontSeamLength += l;
        } else if (facing < -0.3f) {
            m.backSeamLength += l;
        }
    }
    return m;
}

// An n x n grid of unit squares, each split in two, lifted by `height(x, y)`.
uv::FlattenInput gridChart(int n, float (*height)(float, float), std::vector<Vec3>* positions = nullptr) {
    std::vector<Vec3> p;
    for (int y = 0; y <= n; ++y) {
        for (int x = 0; x <= n; ++x) {
            const float fx = static_cast<float>(x) / n;
            const float fy = static_cast<float>(y) / n;
            p.push_back(Vec3{fx, fy, height(fx, fy)});
        }
    }
    uv::FlattenInput input;
    input.vertexCount = static_cast<uint32_t>(p.size());
    const auto at = [n](int x, int y) { return static_cast<uint32_t>(y * (n + 1) + x); };
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            for (const auto& t : {std::array{at(x, y), at(x + 1, y), at(x + 1, y + 1)},
                                  std::array{at(x, y), at(x + 1, y + 1), at(x, y + 1)}}) {
                input.triangles.insert(input.triangles.end(), t.begin(), t.end());
                input.targets.push_back(uv::flatTriangle(p[t[0]], p[t[1]], p[t[2]], 1.0f));
            }
        }
    }
    if (positions != nullptr) {
        *positions = p;
    }
    return input;
}

// UV area over surface area, of the faces `pick` chooses.
template <typename Pick>
double areaRatio(const Mesh& mesh, const std::vector<Vec2>& uvs, Pick pick) {
    double uv = 0.0;
    double surface = 0.0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        if (!pick(f)) {
            continue;
        }
        const Face& face = mesh.faces[f];
        const Vec2 a = uvs[face.firstCorner];
        const Vec3 p = mesh.positions[mesh.corners[face.firstCorner]];
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            const Vec2 b = uvs[face.firstCorner + i];
            const Vec2 c = uvs[face.firstCorner + i + 1];
            uv += 0.5 * std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
            surface += 0.5 * length(cross(mesh.positions[mesh.corners[face.firstCorner + i]] - p,
                                          mesh.positions[mesh.corners[face.firstCorner + i + 1]] - p));
        }
    }
    return surface > 0.0 ? uv / surface : 0.0;
}

double uvArea(const uv::FlattenInput& input, const std::vector<Vec2>& uvs) {
    double area = 0.0;
    for (std::size_t i = 0; i < input.triangles.size(); i += 3) {
        const Vec2 a = uvs[input.triangles[i]];
        const Vec2 b = uvs[input.triangles[i + 1]];
        const Vec2 c = uvs[input.triangles[i + 2]];
        area += 0.5 * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    }
    return area;
}

} // namespace

TEST_CASE("A flat chart flattens to its own shape", "[uv][fewseams]") {
    std::vector<Vec3> positions;
    const uv::FlattenInput input = gridChart(8, [](float, float) { return 0.0f; }, &positions);
    const uv::Flattened flat = uv::flatten(input, 40);
    REQUIRE(flat.ok());
    CHECK(flat.flipped == 0);
    CHECK(std::abs(uvArea(input, flat.uvs) - 1.0) < 1e-4);
    CHECK(flat.meanAreaLog < 1e-4);
    // Every edge keeps its length.
    for (std::size_t i = 0; i < input.triangles.size(); ++i) {
        const uint32_t a = input.triangles[i];
        const uint32_t b = input.triangles[i % 3 == 2 ? i - 2 : i + 1];
        CHECK(std::abs(length(flat.uvs[b] - flat.uvs[a]) - length(positions[b] - positions[a])) < 1e-4);
    }
}

TEST_CASE("A curved chart flattens with no flipped triangle at about its area", "[uv][fewseams]") {
    const uv::FlattenInput input =
        gridChart(16, [](float x, float y) { return 0.6f * std::sin(3.0f * x) * std::cos(2.0f * y); });
    double target = 0.0;
    for (const auto& q : input.targets) {
        target += 0.5 * ((q[1].x - q[0].x) * (q[2].y - q[0].y) - (q[2].x - q[0].x) * (q[1].y - q[0].y));
    }
    const uv::Flattened flat = uv::flatten(input, 40);
    REQUIRE(flat.ok());
    CHECK(flat.flipped == 0);
    CHECK(uvArea(input, flat.uvs) == Catch::Approx(target).epsilon(0.1));
}

TEST_CASE("A density of two gives a region over three times the area", "[uv][fewseams]") {
    // The left half of a flat grid at twice the density: twice the length both ways, so four
    // times the area where ARAP did not blend it with the other half.
    std::vector<Vec3> positions;
    uv::FlattenInput input = gridChart(8, [](float, float) { return 0.0f; }, &positions);
    std::vector<uint8_t> dense(input.targets.size(), 0);
    for (std::size_t t = 0; t < input.targets.size(); ++t) {
        const uint32_t* tri = &input.triangles[3 * t];
        const float x = (positions[tri[0]].x + positions[tri[1]].x + positions[tri[2]].x) / 3.0f;
        if (x < 0.5f) {
            dense[t] = 1;
            input.targets[t] =
                uv::flatTriangle(positions[tri[0]], positions[tri[1]], positions[tri[2]], 2.0f);
        }
    }
    const uv::Flattened flat = uv::flatten(input, 80);
    REQUIRE(flat.ok());
    CHECK(flat.flipped == 0);
    double denseArea = 0.0;
    double sparseArea = 0.0;
    for (std::size_t t = 0; t < input.targets.size(); ++t) {
        const Vec2 a = flat.uvs[input.triangles[3 * t]];
        const Vec2 b = flat.uvs[input.triangles[3 * t + 1]];
        const Vec2 c = flat.uvs[input.triangles[3 * t + 2]];
        (dense[t] ? denseArea : sparseArea) += 0.5 * ((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    }
    WARN("dense / sparse area " << denseArea / sparseArea);
    CHECK(denseArea / sparseArea > 3.0);
}

TEST_CASE("Few seams opens the tutorial head as one chart with its seams off the face", "[uv][fewseams]") {
    const Mesh mesh = loadAsset("tutorial/tutorial_head.obj");
    const Measured few = measure(mesh, uv::UnwrapOptions{});
    CHECK(few.result.method == uv::UnwrapMethod::FewSeams);
    CHECK(few.result.fallback.empty());
    CHECK(few.result.fallbackFaces == 0);
    CHECK(few.result.charts == 1);
    CHECK(few.overlaps.overlappingPairs == 0);
    CHECK(few.stretch.l2 <= 1.15);
    CHECK(few.frontSeamLength < 0.2 * few.seamLength);
    uv::UnwrapOptions charts;
    charts.method = uv::UnwrapMethod::Charts;
    const Measured many = measure(mesh, charts);
    CHECK(many.result.method == uv::UnwrapMethod::Charts);
    CHECK(few.seamLength < 0.5 * many.seamLength);
}

TEST_CASE("Few seams gives a piece it cannot flatten well xatlas's charts", "[uv][fewseams]") {
    // The dog's legs and tail: one chart would stretch too far, so they fall back.
    const Mesh mesh = loadAsset("starters/Dog.obj");
    const Measured m = measure(mesh, uv::UnwrapOptions{});
    CHECK(m.result.method == uv::UnwrapMethod::FewSeams);
    CHECK(m.result.fallbackFaces > 0);
    CHECK(m.result.charts > 1);
    CHECK(m.overlaps.overlappingPairs == 0);
}

TEST_CASE("The texel density Auto UV reports is the one a large chart gets", "[uv][fewseams]") {
    // One chart larger than a tile: xatlas's packer shrank it silently, so the reported
    // density was too high (uv_pack.cpp checks the packed area now).
    const Mesh mesh = loadAsset("tutorial/tutorial_head.obj");
    uv::UnwrapOptions options;
    const uv::UnwrapResult result = uv::unwrap(mesh, UvControls{}, options);
    REQUIRE(result.ok());
    REQUIRE(result.charts == 1);
    const double texelsPerUnit = std::sqrt(areaRatio(mesh, result.uvs, [](uint32_t) { return true; })) *
                                 static_cast<double>(options.resolution);
    CHECK(texelsPerUnit == Catch::Approx(result.texelsPerUnit).epsilon(0.05));
}

TEST_CASE("Painted density gets more texels with either method", "[uv][fewseams]") {
    // Density painted on the face (the +Z side) at strength 2: up to twice the texels per
    // unit length, so up to four times the UV area per surface area. Flattening blends the
    // scale across the edge of the paint (few seams) or over a whole chart (Charts), so a
    // binary mask on a head gets a little over twice the area.
    const Mesh mesh = loadAsset("tutorial/tutorial_head.obj");
    const std::vector<Vec3> normals = computeVertexNormals(mesh);
    UvControls controls;
    controls.density.assign(mesh.vertexCount(), 0.0f);
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        controls.density[v] = normals[v].z > 0.5f ? 1.0f : 0.0f;
    }
    const auto all = [&](uint32_t f, float value) {
        for (const uint32_t v : mesh.faceVertices(f)) {
            if (controls.density[v] != value) {
                return false;
            }
        }
        return true;
    };
    for (const uv::UnwrapMethod method : {uv::UnwrapMethod::FewSeams, uv::UnwrapMethod::Charts}) {
        uv::UnwrapOptions options;
        options.method = method;
        const Measured m = measure(mesh, options, controls);
        CHECK(m.overlaps.overlappingPairs == 0);
        const double dense = areaRatio(mesh, m.result.uvs, [&](uint32_t f) { return all(f, 1.0f); });
        const double sparse = areaRatio(mesh, m.result.uvs, [&](uint32_t f) { return all(f, 0.0f); });
        REQUIRE(sparse > 0.0);
        WARN((method == uv::UnwrapMethod::FewSeams ? "few seams" : "charts")
             << ": dense / sparse " << dense / sparse);
        CHECK(dense / sparse > 2.0);
    }
}

TEST_CASE("Few seams: protect keeps its seams out of a painted area and attract draws them in",
          "[uv][fewseams]") {
    // The front rule off, so only the paint steers. Unsteered, the head's seam runs down
    // its front; protect there moves it off, attract on the back draws it there.
    const Mesh mesh = loadAsset("tutorial/tutorial_head.obj");
    const std::vector<Vec3> normals = computeVertexNormals(mesh);
    uv::UnwrapOptions options;
    options.seamsOffFront = false;
    UvControls protect;
    UvControls attract;
    protect.protect.assign(mesh.vertexCount(), 0.0f);
    attract.attract.assign(mesh.vertexCount(), 0.0f);
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        protect.protect[v] = normals[v].z > 0.0f ? 1.0f : 0.0f;
        attract.attract[v] = normals[v].z < 0.0f ? 1.0f : 0.0f;
    }
    const Measured plain = measure(mesh, options);
    const Measured kept = measure(mesh, options, protect);
    const Measured drawn = measure(mesh, options, attract);
    WARN("front seam: " << plain.frontSeamLength << " plain, " << kept.frontSeamLength
                        << " protected; back seam: " << plain.backSeamLength << " plain, "
                        << drawn.backSeamLength << " attracted");
    CHECK(kept.overlaps.overlappingPairs == 0);
    CHECK(drawn.overlaps.overlappingPairs == 0);
    CHECK(kept.frontSeamLength < 0.5 * plain.frontSeamLength);
    CHECK(drawn.backSeamLength > 2.0 * plain.backSeamLength);
}

TEST_CASE("Few seams: a painted seam of one edge on a closed piece still gives one chart", "[uv][fewseams]") {
    // A one-edge slit is no disk: the piece is opened from it (it fell back whole before).
    const Mesh mesh = loadAsset("starters/Cube.obj");
    const Adjacency adjacency = buildAdjacency(mesh);
    REQUIRE(!adjacency.edges.empty());
    const Edge& edge = adjacency.edges.front();
    UvControls controls;
    controls.seams.assign(mesh.vertexCount(), 0.0f);
    controls.seams[edge.v0] = 1.0f;
    controls.seams[edge.v1] = 1.0f;
    const Measured m = measure(mesh, uv::UnwrapOptions{}, controls);
    CHECK(m.result.seamEdges >= 1);
    CHECK(m.result.method == uv::UnwrapMethod::FewSeams);
    CHECK(m.result.fallbackFaces == 0);
    CHECK(m.result.charts == 1);
    CHECK(m.overlaps.overlappingPairs == 0);
}

TEST_CASE("Few seams can be cancelled while it searches", "[uv][fewseams]") {
    const Mesh mesh = loadAsset("tutorial/tutorial_head.obj");
    int calls = 0;
    double last = 0.0;
    const uv::UnwrapResult result = uv::unwrap(mesh, UvControls{}, uv::UnwrapOptions{}, [&](double fraction) {
        last = fraction;
        return ++calls < 2;
    });
    CHECK(result.cancelled);
    CHECK(calls == 2);
    CHECK(last < 0.5); // inside few seams, not after it
}
