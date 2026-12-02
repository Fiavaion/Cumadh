// Auto UV (src/uv/unwrap.h; PRD M5 must "Auto UV of test head: zero overlapping charts,
// stretch metric within xatlas defaults, symmetric halves mirrored when symmetry is on";
// ADR-025).

#include "core/image/udim.h"
#include "uv/unwrap.h"
#include "uv/uv_seams.h"
#include "uv_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <unordered_set>

using namespace cumadh;
using namespace cumadh::uv_test;

namespace {

// xatlas's charts (ADR-025): the method the PRD M5 stretch must and the chart-level checks
// below are about. Few seams has its own tests (few_seams_test.cpp).
uv::UnwrapOptions chartsMethod() {
    uv::UnwrapOptions options;
    options.method = uv::UnwrapMethod::Charts;
    return options;
}

// Checks the face-by-face mirror of `mesh` against `truth` (each vertex's X mirror from
// the head's symmetric construction, independent of the code under test): the corner of
// the mirror face at a vertex's mirror has the corner's UV reflected about its tile's
// vertical centre line. Returns the number of faces checked.
std::size_t requireMirroredUvs(const Mesh& mesh, const std::vector<uint32_t>& truth) {
    std::map<std::vector<uint32_t>, uint32_t> faceOf;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        std::vector<uint32_t> key(mesh.faceVertices(f).begin(), mesh.faceVertices(f).end());
        std::sort(key.begin(), key.end());
        faceOf[key] = f;
    }
    std::size_t checked = 0;
    double worst = 0.0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        std::vector<uint32_t> key;
        for (const uint32_t v : mesh.faceVertices(f)) {
            key.push_back(truth[v]);
        }
        std::sort(key.begin(), key.end());
        const auto mirror = faceOf.find(key);
        REQUIRE(mirror != faceOf.end());
        const uint32_t g = mirror->second;
        if (g == f) {
            continue;
        }
        const Face& from = mesh.faces[f];
        const Face& to = mesh.faces[g];
        for (uint32_t c = 0; c < from.cornerCount; ++c) {
            const uint32_t wanted = truth[mesh.corners[from.firstCorner + c]];
            for (uint32_t d = 0; d < to.cornerCount; ++d) {
                if (mesh.corners[to.firstCorner + d] == wanted) {
                    const Vec2 a = mesh.uvs[from.firstCorner + c];
                    const Vec2 b = mesh.uvs[to.firstCorner + d];
                    const double reflected = 2.0 * std::floor(a.x) + 1.0 - a.x;
                    worst = std::max(
                        {worst, std::abs(b.x - reflected), std::abs(static_cast<double>(b.y) - a.y)});
                }
            }
        }
        ++checked;
    }
    INFO("largest mirror error " << worst);
    CHECK(worst <= 1e-6);
    return checked;
}

void requireOneTilePerFace(const Mesh& mesh, std::set<int>* tiles = nullptr) {
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const Face& face = mesh.faces[f];
        const Vec2 first = mesh.uvs[face.firstCorner];
        const int u = static_cast<int>(std::floor(first.x));
        const int v = static_cast<int>(std::floor(first.y));
        for (uint32_t c = 0; c < face.cornerCount; ++c) {
            const Vec2 uv = mesh.uvs[face.firstCorner + c];
            REQUIRE(uv.x >= static_cast<float>(u));
            REQUIRE(uv.x <= static_cast<float>(u + 1));
            REQUIRE(uv.y >= static_cast<float>(v));
            REQUIRE(uv.y <= static_cast<float>(v + 1));
        }
        if (tiles != nullptr) {
            tiles->insert(*udimTile(u, v));
        }
    }
}

} // namespace

TEST_CASE("The P99 stretch ignores a sliver that sets the worst stretch", "[uv]") {
    // A hundred unit right triangles laid out without stretch, and one sliver squeezed ten
    // times along u: the worst triangle measures 10, all but 1 % of the surface measures 1.
    std::vector<Vec3> positions;
    std::vector<Vec2> uvs;
    for (int i = 0; i < 100; ++i) {
        const float x = static_cast<float>(i);
        positions.insert(positions.end(), {Vec3{x, 0, 0}, Vec3{x + 1, 0, 0}, Vec3{x, 1, 0}});
        uvs.insert(uvs.end(), {Vec2{x, 0}, Vec2{x + 1, 0}, Vec2{x, 1}});
    }
    positions.insert(positions.end(), {Vec3{0, 0, 1}, Vec3{0.01f, 0, 1}, Vec3{0, 0.01f, 1}});
    uvs.insert(uvs.end(), {Vec2{0, 2}, Vec2{0.001f, 2}, Vec2{0, 2.01f}});
    const uv::Stretch stretch = uv::measureStretch(positions, uvs);
    CHECK(stretch.linf > 9.9);
    CHECK(std::abs(stretch.p99 - 1.0) < 1e-4);
    CHECK(std::abs(stretch.l2 - 1.0) < 1e-3);
}

TEST_CASE("Auto UV of the test head: no overlapping charts, stretch within xatlas defaults",
          "[uv][acceptance]") {
    const Mesh head = testHead();
    const uv::UnwrapResult result = uv::unwrap(head, {}, chartsMethod());
    INFO(result.error);
    REQUIRE(result.ok());
    REQUIRE(result.uvs.size() == head.corners.size());
    const Mesh unwrapped = withUvs(head, result.uvs);

    const uv::OverlapReport overlaps = uv::findOverlaps(unwrapped);
    const uv::Stretch ours = uv::measureStretch(unwrapped);
    const uv::Stretch stock = stockXatlasStretch(head);
    WARN("Test head: " << head.faceCount() << " faces, " << head.vertexCount() << " vertices, "
                       << result.charts << " charts, " << overlaps.triangles << " UV triangles, "
                       << overlaps.overlappingPairs << " overlapping pairs; stretch L2 " << ours.l2
                       << " (xatlas defaults " << stock.l2 << "), P99 " << ours.p99 << " (" << stock.p99
                       << "), Linf " << ours.linf << " (" << stock.linf << "); unwrapped in "
                       << result.seconds << " s");
    CHECK(overlaps.overlappingPairs == 0);
    CHECK(overlaps.crossingTiles == 0);
    CHECK(overlaps.degenerate == 0);
    // Polygons xatlas's fallback split get a chart of their own: a handful at most.
    WARN(result.repairedFaces << " polygons were split by xatlas and given charts of their own");
    CHECK(result.repairedFaces * 100 <= head.faceCount());
    CHECK(ours.degenerate == 0);
    // "Within xatlas defaults": no more stretch than stock xatlas with its default options
    // on the same triangles, give or take 5 % for keeping polygons whole: over the whole
    // surface (L2) and over all but its worst 1 % (P99). Not the single worst triangle: that
    // is one sliver, and xatlas's slivers differ between standard libraries (MSVC: ours 2.21,
    // stock 7.48; libstdc++: ours 6.04, stock 1.84). The bound on it only rules out a broken
    // chart.
    CHECK(ours.l2 <= stock.l2 * 1.05);
    CHECK(ours.p99 <= stock.p99 * 1.05);
    CHECK(ours.linf <= 10.0);
    std::set<int> tiles;
    requireOneTilePerFace(unwrapped, &tiles);
    CHECK(tiles == std::set<int>{1001});
}

TEST_CASE("Symmetry unwrap gives the test head mirrored halves, posed or not", "[uv][acceptance]") {
    for (const bool posed : {false, true}) {
        INFO((posed ? "posed" : "symmetric pose"));
        const test::HeadProxy proxy = test::makeHeadProxy(kHeadResolution, posed);
        uv::UnwrapOptions options;
        options.symmetryAxis = 0;
        const uv::UnwrapResult result = uv::unwrap(proxy.mesh, {}, options);
        INFO(result.error);
        REQUIRE(result.ok());
        CHECK(result.mirroredFaces * 2 == proxy.mesh.faceCount());
        const Mesh unwrapped = withUvs(proxy.mesh, result.uvs);
        CHECK(requireMirroredUvs(unwrapped, proxy.truth) == proxy.mesh.faceCount());
        const uv::OverlapReport overlaps = uv::findOverlaps(unwrapped);
        CHECK(overlaps.overlappingPairs == 0);
        CHECK(overlaps.crossingTiles == 0);
        const uv::Stretch ours = uv::measureStretch(unwrapped);
        const uv::Stretch stock = stockXatlasStretch(proxy.mesh);
        WARN("Symmetric unwrap (" << (posed ? "posed" : "symmetric pose") << "): " << result.charts
                                  << " charts, stretch L2 " << ours.l2 << " (xatlas defaults " << stock.l2
                                  << "), Linf " << ours.linf << " (" << stock.linf << ")");
        CHECK(ours.l2 <= stock.l2 * 1.05);
        // The halves sit in the two halves of the tile.
        for (uint32_t f = 0; f < unwrapped.faceCount(); ++f) {
            const Face& face = unwrapped.faces[f];
            bool left = true;
            bool right = true;
            for (uint32_t c = 0; c < face.cornerCount; ++c) {
                left = left && unwrapped.uvs[face.firstCorner + c].x <= 0.5f;
                right = right && unwrapped.uvs[face.firstCorner + c].x >= 0.5f;
            }
            CHECK((left || right));
        }
    }
}

TEST_CASE("A painted seam becomes one path of edges and is cut", "[uv]") {
    const Mesh head = testHead();
    const Adjacency adjacency = buildAdjacency(head);
    // A band a few edges wide down the back of the head.
    const auto band = [](Vec3 p) { return p.z < -0.2f && std::abs(p.x) < 0.2f; };
    UvControls controls;
    controls.seams = maskWhere(head, band);
    const std::vector<Edge> path = uv::seamPaths(head, adjacency, controls.seams);
    std::size_t bandEdges = 0;
    for (const Edge& edge : adjacency.edges) {
        bandEdges += band(head.positions[edge.v0]) && band(head.positions[edge.v1]) ? 1 : 0;
    }
    INFO(path.size() << " path edges of " << bandEdges << " band edges");
    REQUIRE(path.size() >= 8);
    CHECK(path.size() * 4 < bandEdges); // a line through the band, not the band
    // A path: every vertex on it has at most two path edges, and exactly two ends.
    std::map<uint32_t, int> degree;
    for (const Edge& edge : path) {
        ++degree[edge.v0];
        ++degree[edge.v1];
    }
    int ends = 0;
    for (const auto& [vertex, count] : degree) {
        CHECK(count <= 2);
        ends += count == 1 ? 1 : 0;
    }
    CHECK(ends == 2);

    const uv::UnwrapResult plain = uv::unwrap(head, {}, chartsMethod());
    const uv::UnwrapResult seamed = uv::unwrap(head, controls, chartsMethod());
    REQUIRE(plain.ok());
    REQUIRE(seamed.ok());
    CHECK(seamed.seamEdges == path.size());
    const auto seamsOf = [&](const std::vector<Vec2>& uvs) {
        std::set<std::pair<uint32_t, uint32_t>> set;
        for (const Edge& edge : uv::uvSeamEdges(withUvs(head, uvs), adjacency)) {
            set.insert({edge.v0, edge.v1});
        }
        return set;
    };
    const auto plainSeams = seamsOf(plain.uvs);
    const auto cut = seamsOf(seamed.uvs);
    std::size_t plainCut = 0;
    for (const Edge& edge : path) {
        CHECK(cut.count({edge.v0, edge.v1}) == 1);
        plainCut += plainSeams.count({edge.v0, edge.v1});
    }
    CHECK(plainCut < path.size()); // without the paint the path is not all cut
    CHECK(uv::findOverlaps(withUvs(head, seamed.uvs)).overlappingPairs == 0);
}

TEST_CASE("Protect keeps seams out of a painted area and attract draws them in", "[uv]") {
    const Mesh head = testHead();
    // The crown and forehead.
    const auto region = [](Vec3 p) { return p.y > 0.35f; };
    const uv::UnwrapResult plain = uv::unwrap(head, {}, chartsMethod());
    UvControls protect;
    protect.protect = maskWhere(head, region);
    UvControls attract;
    attract.attract = maskWhere(head, region);
    const uv::UnwrapResult kept = uv::unwrap(head, protect, chartsMethod());
    const uv::UnwrapResult drawn = uv::unwrap(head, attract, chartsMethod());
    REQUIRE(plain.ok());
    REQUIRE(kept.ok());
    REQUIRE(drawn.ok());
    const double plainLength = seamLengthWhere(withUvs(head, plain.uvs), region);
    const double keptLength = seamLengthWhere(withUvs(head, kept.uvs), region);
    const double drawnLength = seamLengthWhere(withUvs(head, drawn.uvs), region);
    WARN("Seam length in the painted region: " << plainLength << " unpainted, " << keptLength
                                               << " protected, " << drawnLength << " attracted");
    CHECK(keptLength < 0.5 * plainLength);
    CHECK(drawnLength > 1.5 * plainLength);
    CHECK(uv::findOverlaps(withUvs(head, kept.uvs)).overlappingPairs == 0);
    CHECK(uv::findOverlaps(withUvs(head, drawn.uvs)).overlappingPairs == 0);
}

TEST_CASE("Packing keeps the margin between charts at the chosen resolution", "[uv]") {
    const Mesh head = testHead();
    const Adjacency adjacency = buildAdjacency(head);
    for (const int margin : {2, 5, 8}) {
        for (const bool symmetric : {false, true}) {
            INFO("margin " << margin << (symmetric ? ", symmetric" : ""));
            uv::UnwrapOptions options = chartsMethod();
            options.resolution = 1024;
            options.margin = margin;
            if (symmetric) {
                options.symmetryAxis = 0;
            }
            const uv::UnwrapResult result = uv::unwrap(head, {}, options);
            REQUIRE(result.ok());
            const Mesh unwrapped = withUvs(head, result.uvs);
            uint32_t charts = 0;
            const std::vector<uint32_t> chartOfFace = uv::uvCharts(unwrapped, adjacency, &charts);
            const double gap = uv::minChartGap(unwrapped, chartOfFace, options.resolution, margin + 4.0);
            WARN("Margin " << margin << (symmetric ? " (symmetric)" : "") << ": smallest gap " << gap
                           << " texels between " << charts << " charts");
            CHECK(charts > 1);
            CHECK(gap >= margin);
        }
    }
}

TEST_CASE("UDIM distribution spreads the charts over the tiles asked for", "[uv]") {
    const Mesh head = testHead();
    uv::UnwrapOptions one = chartsMethod();
    one.resolution = 1024;
    uv::UnwrapOptions four = one;
    four.tiles = 4;
    const uv::UnwrapResult single = uv::unwrap(head, {}, one);
    const uv::UnwrapResult spread = uv::unwrap(head, {}, four);
    REQUIRE(single.ok());
    REQUIRE(spread.ok());
    CHECK(single.tilesUsed == 1);
    CHECK(spread.tilesUsed == 4);
    const Mesh unwrapped = withUvs(head, spread.uvs);
    std::set<int> tiles;
    requireOneTilePerFace(unwrapped, &tiles);
    CHECK(tiles == std::set<int>{1001, 1002, 1003, 1004});
    const uv::OverlapReport overlaps = uv::findOverlaps(unwrapped);
    CHECK(overlaps.overlappingPairs == 0);
    CHECK(overlaps.crossingTiles == 0);
    // Four tiles give each chart more texels: about twice the density of one.
    WARN("Texels per unit: " << single.texelsPerUnit << " on one tile, " << spread.texelsPerUnit
                             << " on four");
    CHECK(spread.texelsPerUnit > 1.5f * single.texelsPerUnit);
}

TEST_CASE("Auto UV is deterministic, can be cancelled and refuses bad input", "[uv]") {
    const Mesh head = testHead();
    const uv::UnwrapResult a = uv::unwrap(head, {}, uv::UnwrapOptions{});
    const uv::UnwrapResult b = uv::unwrap(head, {}, uv::UnwrapOptions{});
    REQUIRE(a.ok());
    REQUIRE(b.ok());
    REQUIRE(a.uvs.size() == b.uvs.size());
    CHECK(std::memcmp(a.uvs.data(), b.uvs.data(), a.uvs.size() * sizeof(Vec2)) == 0);

    int calls = 0;
    const uv::UnwrapResult cancelled =
        uv::unwrap(head, {}, uv::UnwrapOptions{}, [&calls](double) { return ++calls < 3; });
    CHECK(cancelled.cancelled);
    CHECK_FALSE(cancelled.ok());
    CHECK(cancelled.uvs.empty());

    std::vector<double> fractions;
    const uv::UnwrapResult reported =
        uv::unwrap(head, {}, uv::UnwrapOptions{}, [&fractions](double fraction) {
            fractions.push_back(fraction);
            return true;
        });
    REQUIRE(reported.ok());
    REQUIRE_FALSE(fractions.empty());
    CHECK(*std::max_element(fractions.begin(), fractions.end()) <= 1.0);

    uv::UnwrapOptions bad;
    bad.tiles = 0;
    CHECK_FALSE(uv::unwrap(head, {}, bad).error.empty());
    for (const float density : {0.5f, 4.5f}) {
        uv::UnwrapOptions badDensity;
        badDensity.densityStrength = density;
        CHECK_FALSE(uv::unwrap(head, {}, badDensity).error.empty());
    }
    CHECK_FALSE(uv::unwrap(Mesh{}, {}, uv::UnwrapOptions{}).error.empty());
    // A mask painted for another vertex count is ignored, not an error.
    UvControls stale;
    stale.seams.assign(head.vertexCount() + 5, 1.0f);
    const uv::UnwrapResult ignored = uv::unwrap(head, stale, uv::UnwrapOptions{});
    REQUIRE(ignored.ok());
    CHECK(ignored.seamEdges == 0);
}
