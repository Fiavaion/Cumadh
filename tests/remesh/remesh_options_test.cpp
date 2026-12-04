// The remesh options (src/remesh/remesh.h, symmetry_cut.h; PRD M5 "target polycount,
// adaptive density, preserve sharp edges, symmetry, keep-freeze-as-boundary"; ADR-024).

#include "core/mesh/primitives.h"
#include "remesh/frozen_border.h"
#include "remesh/remesh.h"
#include "remesh/remesh_piece.h"
#include "remesh_test_meshes.h"
#include "remesh_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <set>
#include <vector>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

RemeshResult run(Mesh surface, const RemeshOptions& options) {
    RemeshSource source;
    source.surface = std::move(surface);
    ReprojectSettings levels;
    levels.levels = options.levels;
    return remeshSurface(source, options, levels, {});
}

// The exact bits of a position, for finding mirror images that must match exactly.
std::array<uint32_t, 3> bitsOf(Vec3 p) {
    return {std::bit_cast<uint32_t>(p.x + 0.0f), std::bit_cast<uint32_t>(p.y + 0.0f),
            std::bit_cast<uint32_t>(p.z + 0.0f)}; // + 0: -0 and +0 alike
}

// Points of the scan's surface (remesh_test::makeScanLikeMesh) where y = `height`: the
// smooth curve a mask frozen above that height borders on, `count` of them around it.
std::vector<Vec3> scanContour(float height, int count) {
    std::vector<Vec3> points;
    for (int i = 0; i < count; ++i) {
        const float azimuth = 6.2831853f * static_cast<float>(i) / static_cast<float>(count);
        const auto at = [&](float elevation) {
            const Vec3 u{std::cos(elevation) * std::cos(azimuth), std::sin(elevation),
                         std::cos(elevation) * std::sin(azimuth)};
            return u * remesh_test::scanRadius(u);
        };
        float low = 0.0f;
        float high = 1.5f;
        for (int step = 0; step < 40; ++step) { // y rises with the elevation here
            const float mid = 0.5f * (low + high);
            (at(mid).y < height ? low : high) = mid;
        }
        points.push_back(at(0.5f * (low + high)));
    }
    return points;
}

} // namespace

TEST_CASE("Symmetry gives a mirrored base mesh with a closed seam", "[remesh]") {
    RemeshOptions options;
    options.targetFaces = 800;
    options.levels = 1;
    options.symmetry = MirrorPlane{0, 0.0f};
    const RemeshResult result = run(remesh_test::makeSymmetricMesh(24000), options);
    INFO(result.error);
    REQUIRE(result.ok);
    const Mesh& base = result.mesh->base();
    CHECK(result.report.unweldedSeam == 0);
    CHECK(result.report.base.boundaryEdges == 0);
    CHECK(result.report.base.nonManifoldEdges == 0);
    CHECK(result.report.base.quadFraction() >= 0.98);

    // Every vertex's mirror image is a vertex (exactly: the plane goes through the origin).
    std::map<std::array<uint32_t, 3>, uint32_t> at;
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        at.emplace(bitsOf(base.positions[v]), v);
    }
    std::vector<uint32_t> partner(base.vertexCount());
    uint32_t onPlane = 0;
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        const Vec3 p = base.positions[v];
        const auto found = at.find(bitsOf({-p.x, p.y, p.z}));
        REQUIRE(found != at.end());
        partner[v] = found->second;
        onPlane += partner[v] == v ? 1 : 0;
    }
    CHECK(onPlane > 0); // the seam
    // And every face's mirror image is a face.
    std::set<std::vector<uint32_t>> faces;
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        const std::span<const uint32_t> v = base.faceVertices(f);
        std::vector<uint32_t> key(v.begin(), v.end());
        std::sort(key.begin(), key.end());
        faces.insert(key);
    }
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        std::vector<uint32_t> mirrored;
        for (const uint32_t v : base.faceVertices(f)) {
            mirrored.push_back(partner[v]);
        }
        std::sort(mirrored.begin(), mirrored.end());
        REQUIRE(faces.count(mirrored) == 1);
    }
}

TEST_CASE("Symmetry is refused for a mesh the plane does not cross", "[remesh]") {
    RemeshOptions options;
    options.targetFaces = 200;
    options.symmetry = MirrorPlane{0, 5.0f};
    const RemeshResult result = run(remesh_test::makeScanLikeMesh(4000), options);
    CHECK_FALSE(result.ok);
    CHECK(result.error.find("symmetry plane") != std::string::npos);
}

TEST_CASE("Keeping the frozen region as a boundary puts an edge loop on its border", "[remesh]") {
    Mesh scan = remesh_test::makeScanLikeMesh(24000);
    scan.freeze.resize(scan.vertexCount());
    for (uint32_t v = 0; v < scan.vertexCount(); ++v) {
        scan.freeze[v] = scan.positions[v].y > 0.3f ? 1.0f : 0.0f;
    }
    const FrozenBorder smoothed = frozenBorder(scan, 1200);
    REQUIRE(smoothed.constraints.featureEdges.size() > 50);
    const std::vector<Vec3> border = scanContour(0.3f, 400);

    RemeshOptions options;
    options.targetFaces = 1200;
    options.levels = 1;
    // Not pre-coarsened (24 k triangles is over 10 per quad), so the border QuadriFlow is given
    // is the one computed above on the full scan.
    options.coarseTrianglesPerQuad = 0;
    const RemeshResult free = run(scan, options);
    options.keepFrozenBoundary = true;
    const RemeshResult kept = run(scan, options);
    INFO(free.error << kept.error);
    REQUIRE(free.ok);
    REQUIRE(kept.ok);
    CHECK(kept.report.frozenBorderEdges == smoothed.constraints.featureEdges.size());
    CHECK(kept.report.base.quadFraction() >= 0.98);
    CHECK(kept.report.base.nonManifoldEdges == 0);

    // The border's distance from the new edges, in units of the new quads' side: its mean
    // and its worst point.
    const auto measure = [&](const Mesh& base, double& mean, double& worst) {
        const double side = std::sqrt(remesh_test::areaOf(base) / base.faceCount());
        const std::vector<float> d = remesh_test::distancesToEdges(border, base);
        mean = remesh_test::meanOf(d) / side;
        worst = *std::max_element(d.begin(), d.end()) / side;
    };
    double keptMean = 0.0, keptWorst = 0.0, freeMean = 0.0, freeWorst = 0.0;
    measure(kept.mesh->base(), keptMean, keptWorst);
    measure(free.mesh->base(), freeMean, freeWorst);
    INFO("the frozen border from the nearest new edge, in quad sides (mean / worst): kept "
         << keptMean << " / " << keptWorst << ", free " << freeMean << " / " << freeWorst);
    // QuadriFlow shuffles with std::shuffle, whose sequence differs between standard
    // libraries, so the quads differ too (kept: MSVC 0.06 / 0.16, libstdc++ 0.10 / 0.38; free:
    // 0.18 / 0.52-0.55 on both). Bars both meet with margin and a run without the option
    // fails: the mean well under the free run's, and no border point as far from an edge as
    // a quad's centre (half a side) is.
    CHECK(keptMean < 0.7 * freeMean);
    CHECK(keptWorst < 0.45);

    // The new mesh is frozen where the old one was (sampled at the base, carried up).
    const Mesh& base = kept.mesh->base();
    REQUIRE(base.freeze.size() == base.vertexCount());
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        if (base.positions[v].y > 0.4f) {
            REQUIRE(base.freeze[v] == 1.0f);
        } else if (base.positions[v].y < 0.2f) {
            REQUIRE(base.freeze[v] == 0.0f);
        }
    }
    const Mesh& top = kept.mesh->level(kept.mesh->highestLevel());
    CHECK(top.freeze.size() == top.vertexCount());
}

TEST_CASE("Preserving sharp edges puts edge loops on a box's edges", "[remesh]") {
    const Mesh box = remesh_test::makeBoxMesh(40);
    std::vector<Vec3> edgePoints; // 12 cube edges, 15 points each, away from the corners
    for (int axis = 0; axis < 3; ++axis) {
        for (int corner = 0; corner < 4; ++corner) {
            for (int i = 1; i <= 15; ++i) {
                float c[3];
                c[axis] = -1.0f + 2.0f * static_cast<float>(i) / 16.0f;
                c[(axis + 1) % 3] = (corner & 1) ? 1.0f : -1.0f;
                c[(axis + 2) % 3] = (corner & 2) ? 1.0f : -1.0f;
                edgePoints.push_back({c[0], c[1], c[2]});
            }
        }
    }
    RemeshOptions options;
    options.targetFaces = 600;
    options.levels = 1;
    // Measured in uniform quad sides: uniform density (adaptive density is on by default since
    // rework R4 and would put smaller quads along the edges).
    options.adaptiveDensity = false;
    const RemeshResult rounded = run(box, options);
    options.preserveSharpEdges = true;
    const RemeshResult sharp = run(box, options);
    INFO(rounded.error << sharp.error);
    REQUIRE(rounded.ok);
    REQUIRE(sharp.ok);
    CHECK(sharp.report.base.quadFraction() >= 0.98);
    CHECK(sharp.report.base.nonManifoldEdges == 0);
    // In units of the new quads' side: the box's edges from the nearest new edge (the
    // worst point), and its corners from the nearest new vertex (the worst corner).
    const auto measure = [&](const Mesh& base, double& edgeWorst, double& cornerWorst) {
        const double side = std::sqrt(24.0 / base.faceCount());
        const std::vector<float> d = remesh_test::distancesToEdges(edgePoints, base);
        edgeWorst = *std::max_element(d.begin(), d.end()) / side;
        cornerWorst = 0.0;
        for (int corner = 0; corner < 8; ++corner) {
            const Vec3 c{(corner & 1) ? 1.0f : -1.0f, (corner & 2) ? 1.0f : -1.0f,
                         (corner & 4) ? 1.0f : -1.0f};
            float nearest = 1e30f;
            for (const Vec3& p : base.positions) {
                nearest = std::min(nearest, length(p - c));
            }
            cornerWorst = std::max(cornerWorst, nearest / side);
        }
    };
    double sharpEdge = 0.0, sharpCorner = 0.0, roundedEdge = 0.0, roundedCorner = 0.0;
    measure(sharp.mesh->base(), sharpEdge, sharpCorner);
    measure(rounded.mesh->base(), roundedEdge, roundedCorner);
    INFO("box edges and corners from the new mesh, in quad sides: sharp "
         << sharpEdge << " / " << sharpCorner << ", without " << roundedEdge << " / " << roundedCorner);
    CHECK(sharpEdge < 0.05);
    CHECK(sharpCorner < 0.05);
    CHECK(sharpCorner < 0.3 * roundedCorner);
}

TEST_CASE("Adaptive density gives smaller quads where the surface curves", "[remesh]") {
    // A box: flat faces, and curvature only along its edges. The mean area of the quads
    // near an edge over that of the quads inside a face: about 1 for even quads.
    const auto ratio = [](const Mesh& mesh) {
        double near = 0.0, inside = 0.0;
        int nearCount = 0, insideCount = 0;
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            Vec3 c{};
            for (const uint32_t v : mesh.faceVertices(f)) {
                c = c + mesh.positions[v];
            }
            c = c / static_cast<float>(mesh.faces[f].cornerCount);
            int high = 0;
            for (const float x : {c.x, c.y, c.z}) {
                high += std::fabs(x) > 0.8f ? 1 : 0;
            }
            int middle = 0;
            for (const float x : {c.x, c.y, c.z}) {
                middle += std::fabs(x) < 0.5f ? 1 : 0;
            }
            const double area = length(polygonNormalTimesTwoArea(mesh, f));
            if (high >= 2) {
                near += area;
                ++nearCount;
            } else if (middle == 2) {
                inside += area;
                ++insideCount;
            }
        }
        return (near / nearCount) / (inside / insideCount);
    };
    const Mesh box = remesh_test::makeBoxMesh(40);
    RemeshOptions options;
    options.targetFaces = 600;
    options.levels = 1;
    options.adaptiveDensity = false; // on by default (rework R4)
    const RemeshResult even = run(box, options);
    options.adaptiveDensity = true;
    const RemeshResult adaptive = run(box, options);
    INFO(even.error << adaptive.error);
    REQUIRE(even.ok);
    REQUIRE(adaptive.ok);
    CHECK(adaptive.report.base.quadFraction() >= 0.98);
    CHECK(adaptive.report.base.nonManifoldEdges == 0);
    const double evenRatio = ratio(even.mesh->base());
    const double adaptiveRatio = ratio(adaptive.mesh->base());
    INFO("quad area near the box's edges over inside its faces: even "
         << evenRatio << ", adaptive " << adaptiveRatio << "; faces " << even.mesh->base().faceCount() << ", "
         << adaptive.mesh->base().faceCount() << "; untangled " << even.report.untangledVertices << ", "
         << adaptive.report.untangledVertices << " (folds left " << even.report.untangleFoldsLeft << ", "
         << adaptive.report.untangleFoldsLeft << ")");
    CHECK(adaptiveRatio < 0.7 * evenRatio);
    // The density is normalised: the face count stays near the target.
    CHECK(adaptive.mesh->base().faceCount() > 400);
    CHECK(adaptive.mesh->base().faceCount() < 900);
}

TEST_CASE("With no levels the new mesh has the target's faces and lies on the surface", "[remesh]") {
    // The 2026-12-04 hand test: a remesh to 20 000 quads showed 300 000 faces (two automatic
    // levels on top). With levels 0 the base is the result: near the target's count, and its
    // vertices on the old surface rather than a cage outside it.
    RemeshOptions options;
    options.targetFaces = 1500;
    options.levels = 0;
    const RemeshResult result = run(remesh_test::makeScanLikeMesh(60000), options);
    INFO(result.error);
    REQUIRE(result.ok);
    const MultiresMesh& mesh = *result.mesh;
    CHECK(mesh.levelCount() == 1);
    const Mesh& base = mesh.base();
    INFO("faces " << base.faceCount() << ", retries " << result.report.seedRetries);
    CHECK(std::fabs(static_cast<double>(base.faceCount()) - 1500.0) <= kCountTolerance * 1500.0);
    float farthest = 0.0f;
    for (const Vec3 p : base.positions) {
        const float r = length(p);
        farthest = std::max(farthest, std::fabs(r - remesh_test::scanRadius(p * (1.0f / r))));
    }
    INFO("farthest vertex from the surface: " << farthest);
    CHECK(farthest < 0.01f);
}
