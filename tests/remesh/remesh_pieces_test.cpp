// Models of several pieces and the reprojection that cannot cross a fold (ADR-024 amendments
// "Per piece" and "Fold-safe reprojection"; docs/design/remesh-rework.md R2), on small
// generated fixtures: two touching pieces, a tiny piece beside a big one, a slab thinner than
// a quad, two pieces cut by the symmetry plane. The Skull starter's 30 pieces are checked by
// the quality tool (cumadh_remesh_quality, its pieces column) and the hidden starters test.
//
// Diagnostics (hidden, by hand): the Skull starter's remesh, measured per level, its OBJs
// written and rendered. They write to the folder named by the environment variable
// CUMADH_REMESH_DIAG_DIR and are skipped without it. The quality tool cumadh_remesh_quality
// (tests/bench/remesh_quality.cpp) measures the whole starter set; these stay for looking
// at one model's levels and pieces.

#include "bake/correspondence.h"
#include "core/math/bounds.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/normals.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "io/obj.h"
#include "remesh/bridges.h"
#include "remesh/closest_point.h"
#include "remesh/mesh_cleanup.h"
#include "remesh/mesh_pieces.h"
#include "remesh/remesh.h"
#include "remesh/remesh_piece.h"
#include "remesh/symmetry_cut.h"
#include "remesh_render.h"
#include "remesh_test_meshes.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::remesh;

namespace fixtures {

Mesh sphereAt(Vec3 centre, float radius, uint32_t n) {
    Mesh mesh = makeQuadSphere(n);
    for (Vec3& p : mesh.positions) {
        p = centre + p * radius;
    }
    return mesh;
}

Mesh both(const Mesh& a, const Mesh& b) {
    const std::vector<Mesh> parts{a, b};
    return joinPieces(parts);
}

RemeshResult remeshOf(const Mesh& mesh, uint32_t target, std::optional<MirrorPlane> symmetry = std::nullopt) {
    RemeshSource source;
    source.surface = mesh;
    RemeshOptions options;
    options.targetFaces = target;
    options.symmetry = symmetry;
    return remeshSurface(source, options, {}, {});
}

} // namespace fixtures

TEST_CASE("A mesh's pieces are found, taken apart and joined again", "[remesh]") {
    const Mesh a = fixtures::sphereAt({-2, 0, 0}, 1.0f, 4);
    const Mesh b = fixtures::sphereAt({2, 0, 0}, 0.5f, 3);
    const Mesh model = fixtures::both(a, b);
    const MeshPieces pieces = findPieces(model);
    REQUIRE(pieces.count == 2);
    const Mesh first = extractPiece(model, pieces, 0);
    const Mesh second = extractPiece(model, pieces, 1);
    CHECK(first.faceCount() == a.faceCount());
    CHECK(second.faceCount() == b.faceCount());
    CHECK(first.positions == a.positions);
    CHECK(second.positions == b.positions);
}

TEST_CASE("Each piece gets its area's share of the target, and at least the minimum", "[remesh]") {
    // 1 / 101 of 1000 is under the minimum: held at 200, the rest to the big piece.
    CHECK(pieceTargets(std::vector<double>{100.0, 1.0}, 1000, 200) == std::vector<uint32_t>{800, 200});
    CHECK(pieceTargets(std::vector<double>{1.0, 1.0}, 2000, 200) == std::vector<uint32_t>{1000, 1000});
    CHECK(pieceTargets(std::vector<double>{1.0, 1.0}, 100, 200) == std::vector<uint32_t>{200, 200});
    CHECK(pieceTargets(std::vector<double>{3.0}, 500, 200) == std::vector<uint32_t>{500});
}

TEST_CASE("A short piece is retried by its shortfall, between 1 and 4 times its target", "[remesh]") {
    // A thin tooth: 74 of 200 quads, so ask 200 / (74 / 200).
    CHECK(retryTarget(200, 200, 74) == 541);
    // Nothing usable: twice the last ask, at most 4 times the target.
    CHECK(retryTarget(200, 200, 0) == 400);
    CHECK(retryTarget(200, 800, 0) == 800);
    CHECK(retryTarget(200, 200, 10) == 800);
    // The Skull's guided cranium before R6: asked 25 746 (twice 12 873), it gave 23 069, over the
    // ceiling; the next ask comes back down towards the target and stays under the ceiling.
    const uint32_t next = retryTarget(12873, 25746, 23069);
    CHECK(next >= 12873);
    CHECK(static_cast<double>(next) <= kRetryCeiling * 12873.0);
    // An attempt over the target never asks for less than the target.
    CHECK(retryTarget(1000, 1000, 3000) == 1000);
}

TEST_CASE("A seed retry is kept only when clearly better, nearer first", "[remesh]") {
    const AttemptScore seed0{100, 1.0f};
    // Ties, and an attempt no better on either measure, keep seed 0.
    CHECK_FALSE(preferAttempt(seed0, seed0));
    CHECK_FALSE(preferAttempt({110, 1.1f}, seed0));
    // Comparable distances (within kAttemptRatio): the fewer folds win, then the smaller distance.
    CHECK(preferAttempt({80, 1.2f}, seed0));
    CHECK_FALSE(preferAttempt({120, 0.8f}, seed0));
    CHECK(preferAttempt({100, 0.9f}, seed0));
    // Swapped, the comparable pair goes the other way.
    CHECK(preferAttempt(seed0, AttemptScore{120, 0.8f}));
    // Much nearer wins despite more folds, unless it also has more than kAttemptRatio times as many.
    CHECK(preferAttempt({120, 0.7f}, seed0));
    CHECK_FALSE(preferAttempt({140, 0.7f}, seed0));
    // Much farther loses despite fewer folds.
    CHECK_FALSE(preferAttempt({50, 1.4f}, seed0));
    // Within the count tolerance wins over outside it, whatever else (2026-12-04).
    CHECK(preferAttempt({200, 2.0f, true}, AttemptScore{0, 1.0f, false}));
    CHECK_FALSE(preferAttempt({0, 0.5f, false}, seed0));

    // As measured (fitted base's folds, distance in model units). The Head: seed 1 is much
    // nearer than seed 0, then seed 2 has fewer folds at a comparable distance.
    CHECK(preferAttempt({86, 0.00348f}, AttemptScore{83, 0.00475f}));
    CHECK(preferAttempt({63, 0.00397f}, AttemptScore{86, 0.00348f}));
    // The Rabbit: seed 0's single fold stays (its top level 1 folded edge, seed 1's 47, seed 2's 75).
    CHECK_FALSE(preferAttempt({4, 0.00261f}, AttemptScore{1, 0.00328f}));
    CHECK_FALSE(preferAttempt({6, 0.00535f}, AttemptScore{1, 0.00328f}));
    // The Female Body: seed 0 is much nearer than either other, which have far fewer folds.
    CHECK_FALSE(preferAttempt({141, 0.03265f}, AttemptScore{233, 0.01299f}));
    CHECK_FALSE(preferAttempt({171, 0.01850f}, AttemptScore{233, 0.01299f}));
}

TEST_CASE("A quad across a wall thinner than itself is a bridge; on one side or across a gap it is not",
          "[remesh]") {
    // Two slabs 0.02 thick, 0.1 apart: A's top faces +z at z = 0.01, B's bottom -z at z = 0.09.
    Mesh slabs = remesh_test::makeBoxMesh(4);
    for (Vec3& p : slabs.positions) {
        p.z *= 0.01f;
    }
    const Mesh a = slabs;
    const auto offset = static_cast<uint32_t>(a.vertexCount());
    for (const Vec3& p : a.positions) {
        slabs.positions.push_back({p.x, p.y, p.z + 0.1f});
    }
    for (uint32_t f = 0; f < a.faceCount(); ++f) {
        const std::span<const uint32_t> v = a.faceVertices(f);
        slabs.addFace({v[0] + offset, v[1] + offset, v[2] + offset});
    }
    bake::SourceSurface surface;
    std::string error;
    REQUIRE(bake::buildSourceSurface(slabs, true, surface, error));

    Mesh base;
    base.positions = {// on A's top
                      {0.0f, 0.0f, 0.01f},
                      {0.2f, 0.0f, 0.01f},
                      {0.2f, 0.2f, 0.01f},
                      {0.0f, 0.2f, 0.01f},
                      // over A's edge-on wall: two corners on its top, two on its bottom
                      {0.5f, 0.5f, 0.01f},
                      {0.7f, 0.5f, 0.01f},
                      {0.7f, 0.7f, -0.01f},
                      {0.5f, 0.7f, -0.01f},
                      // across the gap: two on A's top, two on B's bottom, facing each other
                      {-0.5f, -0.5f, 0.01f},
                      {-0.3f, -0.5f, 0.01f},
                      {-0.3f, -0.3f, 0.09f},
                      {-0.5f, -0.3f, 0.09f}};
    base.addFace({0, 1, 2, 3});
    base.addFace({4, 5, 6, 7});
    base.addFace({8, 9, 10, 11});
    const std::vector<Vec3> centres = bridgeCentres(base, surface);
    REQUIRE(centres.size() == 1);
    CHECK(length(centres[0] - Vec3{0.6f, 0.6f, 0.0f}) < 1e-5f);
}

TEST_CASE("The density is raised around bridges, fully within the band, eased out to the reach", "[remesh]") {
    const Mesh box = remesh_test::makeBoxMesh(8); // vertices 0.25 apart on [-1, 1]^3
    std::vector<float> density(box.vertexCount(), 1.0f);
    const float side = 0.2f; // the band 0.2, the reach 0.4
    const std::vector<Vec3> centres = {{0.0f, 0.0f, 1.0f}};
    raiseDensity(density, box, centres, side);
    for (uint32_t v = 0; v < box.vertexCount(); ++v) {
        const float d = length(box.positions[v] - centres[0]);
        if (d <= kBridgeBand * side) {
            CHECK(density[v] == kBridgeBoost);
        } else if (d >= kBridgeReach * side) {
            CHECK(density[v] == 1.0f);
        } else {
            CHECK(density[v] > 1.0f);
            CHECK(density[v] < kBridgeBoost);
        }
    }
    CHECK(density[0] == 1.0f);
    // A density of another size (uniform: none) is left as it is.
    std::vector<float> none;
    raiseDensity(none, box, centres, side);
    CHECK(none.empty());
}

TEST_CASE("A region search takes only the surface facing its way, inside its sphere", "[remesh]") {
    // A slab 0.02 thick: its top faces +z at z = 0.01, its bottom -z at z = -0.01.
    Mesh slab = remesh_test::makeBoxMesh(4);
    for (Vec3& p : slab.positions) {
        p.z *= 0.01f;
    }
    bake::SourceSurface surface;
    std::string error;
    REQUIRE(bake::buildSourceSurface(slab, true, surface, error));
    const Vec3 p{0.1f, 0.2f, 0.004f}; // nearer the top
    CHECK(std::fabs(closestPoint(*surface.bvh, slab, p).point.z - 0.01f) < 1e-6f);
    const SurfaceRegion down{p, 1.0f, {0, 0, -1}};
    const ClosestPoint bottom = regionClosest(*surface.bvh, slab, p, down);
    REQUIRE(bottom.found);
    CHECK(std::fabs(bottom.point.z + 0.01f) < 1e-6f);
    // Along +z the line meets the top first; facing -z only the bottom counts, behind it.
    const ClosestPoint hit = regionHit(*surface.bvh, slab, p, {0, 0, 1}, 1.0f, down);
    REQUIRE(hit.found);
    CHECK(std::fabs(hit.point.z + 0.01f) < 1e-6f);
    CHECK(std::fabs(hit.distance - 0.014f) < 1e-6f);
    // Outside the sphere nothing is found.
    const SurfaceRegion far{{5, 5, 5}, 0.1f, {0, 0, 1}};
    CHECK_FALSE(regionClosest(*surface.bvh, slab, p, far).found);
    CHECK_FALSE(regionHit(*surface.bvh, slab, p, {0, 0, 1}, 1.0f, far).found);
}

TEST_CASE("A region search finds what a search of every triangle finds", "[remesh]") {
    // A box of 8 x 8 quads a side, its vertices jittered so faces lean every way, searched from
    // points inside and outside it, in spheres of every size (unbounded as the cage fit asks),
    // facing every way: the BVH's nearest-first walk must give the least (distance, face, fan)
    // that a pass over all triangles gives.
    Mesh box = remesh_test::makeBoxMesh(8);
    uint32_t state = 12345u;
    const auto next = [&state]() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / static_cast<float>(1u << 24) * 2.0f - 1.0f;
    };
    for (Vec3& p : box.positions) {
        p += Vec3{next(), next(), next()} * 0.04f;
    }
    bake::SourceSurface surface;
    std::string error;
    REQUIRE(bake::buildSourceSurface(box, true, surface, error));
    const auto everyTriangle = [&box](Vec3 p, const SurfaceRegion& region) {
        ClosestPoint best;
        float bestSquared = std::numeric_limits<float>::max();
        const float radiusSquared = region.radius * region.radius;
        for (uint32_t f = 0; f < box.faceCount(); ++f) {
            const std::span<const uint32_t> v = box.faceVertices(f);
            for (std::size_t k = 1; k + 1 < v.size(); ++k) {
                const Vec3 a = box.positions[v[0]];
                const Vec3 b = box.positions[v[k]];
                const Vec3 c = box.positions[v[k + 1]];
                if (dot(cross(b - a, c - a), region.facing) < 0.0f) {
                    continue;
                }
                Vec3 w = closestOnTriangle(p, a, b, c);
                Vec3 q = a * w.x + b * w.y + c * w.z;
                if (const Vec3 d = q - region.centre; dot(d, d) > radiusSquared) {
                    w = closestOnTriangle(region.centre, a, b, c);
                    q = a * w.x + b * w.y + c * w.z;
                    if (const Vec3 e = q - region.centre; dot(e, e) > radiusSquared) {
                        continue;
                    }
                }
                const Vec3 d = q - p;
                if (const float squared = dot(d, d); !best.found || squared < bestSquared) {
                    best.found = true; // faces and fans in increasing order: the first of a tie stays
                    best.point = q;
                    best.face = f;
                    bestSquared = squared;
                }
            }
        }
        return best;
    };
    const float radii[] = {0.05f, 0.3f, 1.0f, std::numeric_limits<float>::max()};
    int compared = 0;
    int found = 0;
    for (int i = 0; i < 200; ++i) {
        const Vec3 p = Vec3{next(), next(), next()} * 1.5f;
        const Vec3 centre = p + Vec3{next(), next(), next()} * 0.2f;
        const Vec3 facing = i % 5 == 0 ? Vec3{} : Vec3{next(), next(), next()};
        for (const float radius : radii) {
            const SurfaceRegion region{centre, radius, facing};
            const ClosestPoint expected = everyTriangle(p, region);
            const ClosestPoint got = regionClosest(*surface.bvh, box, p, region);
            INFO("query " << i << ", radius " << radius);
            REQUIRE(got.found == expected.found);
            if (got.found) {
                CHECK(got.face == expected.face);
                CHECK(got.point == expected.point);
                ++found;
            }
            ++compared;
        }
    }
    CHECK(compared == 800);
    CHECK(found > 400); // the small spheres miss the surface often; most others reach it
}

TEST_CASE("Two touching pieces are remeshed and reprojected each on its own", "[remesh]") {
    // Two unit spheres 0.02 apart: neither's levels may take the other's surface.
    const Mesh model = fixtures::both(fixtures::sphereAt({-1.01f, 0, 0}, 1.0f, 12),
                                      fixtures::sphereAt({1.01f, 0, 0}, 1.0f, 12));
    const RemeshResult result = fixtures::remeshOf(model, 800);
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(result.report.pieces == 2);
    CHECK(result.report.keptPieces == 0);
    const MultiresMesh& mesh = *result.mesh;
    CHECK(findPieces(mesh.base()).count == 2);
    const Mesh& top = mesh.level(mesh.highestLevel());
    const MeshPieces pieces = findPieces(top);
    REQUIRE(pieces.count == 2);
    // Per piece, which side it is on (its first vertex's), and every vertex stays there and on
    // its own sphere.
    std::vector<float> side(pieces.count, 0.0f);
    for (uint32_t v = top.vertexCount(); v-- > 0;) {
        side[pieces.pieceOfVertex[v]] = top.positions[v].x;
    }
    uint32_t strays = 0;
    float worst = 0.0f;
    for (uint32_t v = 0; v < top.vertexCount(); ++v) {
        const Vec3 p = top.positions[v];
        const bool left = side[pieces.pieceOfVertex[v]] < 0.0f;
        strays += (p.x < 0.0f) != left ? 1 : 0;
        worst = std::max(worst, std::fabs(length(p - Vec3{left ? -1.01f : 1.01f, 0, 0}) - 1.0f));
    }
    CHECK(strays == 0);
    CHECK(worst < 0.01f); // the 12 x 12 quad sphere's chords are about 0.003 deep
}

TEST_CASE("A tiny piece beside a big one is given quads enough to keep its shape", "[remesh]") {
    // 0.36 % of the area: 3 of 800 quads by area, kMinimumPieceQuads instead.
    const float radius = 0.06f;
    const Vec3 centre{1.5f, 0, 0};
    const Mesh model =
        fixtures::both(fixtures::sphereAt({0, 0, 0}, 1.0f, 12), fixtures::sphereAt(centre, radius, 8));
    const RemeshResult result = fixtures::remeshOf(model, 800);
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(result.report.pieces == 2);
    CHECK(result.report.keptPieces == 0);
    const Mesh& base = result.mesh->base();
    uint32_t small = 0;
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        small += base.positions[base.faceVertices(f)[0]].x > 1.2f ? 1 : 0;
    }
    CHECK(small >= kMinimumPieceQuads / 2);
    const Mesh& top = result.mesh->level(result.mesh->highestLevel());
    float worst = 0.0f;
    for (const Vec3& p : top.positions) {
        if (p.x > 1.2f) {
            worst = std::max(worst, std::fabs(length(p - centre) - radius));
        }
    }
    CHECK(worst < 0.05f * radius);
}

TEST_CASE("Reprojection keeps the two sides of a slab thinner than a quad apart", "[remesh]") {
    // 0.06 thick, quads about 0.12 wide: the smoothed levels lie between the sides, and a
    // vertex that took the nearest hit either way could land on the far one.
    constexpr float kHalf = 0.03f;
    Mesh slab = remesh_test::makeBoxMesh(24);
    for (Vec3& p : slab.positions) {
        p.z *= kHalf;
    }
    const RemeshResult result = fixtures::remeshOf(slab, 600);
    INFO(result.error);
    REQUIRE(result.ok);
    const Mesh& top = result.mesh->level(result.mesh->highestLevel());
    const std::vector<Vec3> normals = computeVertexNormals(top);
    uint32_t crossed = 0;
    uint32_t inner = 0;
    for (uint32_t v = 0; v < top.vertexCount(); ++v) {
        const Vec3 p = top.positions[v];
        if (std::fabs(p.x) > 0.7f || std::fabs(p.y) > 0.7f) {
            continue; // away from the rim
        }
        ++inner;
        crossed +=
            (p.z > 0.0f) != (normals[v].z > 0.0f) || std::fabs(std::fabs(p.z) - kHalf) > 0.2f * kHalf ? 1 : 0;
    }
    CHECK(inner > 100);
    CHECK(crossed == 0);
}

TEST_CASE("With symmetry, pieces the plane cuts weld into as many pieces", "[remesh]") {
    const Mesh model =
        fixtures::both(fixtures::sphereAt({0, 0, 0}, 1.0f, 12), fixtures::sphereAt({0, 1.6f, 0}, 0.3f, 8));
    const MirrorPlane plane{0, 0.0f};
    CHECK(hasSeam(cutAtPlane(model, plane, 1e-6f), plane, 1e-6f));
    CHECK_FALSE(hasSeam(model, plane, 1e-6f));
    const RemeshResult result = fixtures::remeshOf(model, 800, plane);
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(result.report.pieces == 2);
    CHECK(result.report.unweldedSeam == 0);
    CHECK(findPieces(result.mesh->base()).count == 2);
}

namespace {

uint32_t countPieces(const Mesh& mesh) {
    std::vector<uint32_t> parent(mesh.vertexCount());
    std::iota(parent.begin(), parent.end(), 0u);
    auto find = [&](uint32_t v) {
        while (parent[v] != v) {
            parent[v] = parent[parent[v]];
            v = parent[v];
        }
        return v;
    };
    std::vector<char> used(mesh.vertexCount(), 0);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const auto v = mesh.faceVertices(f);
        for (std::size_t k = 0; k < v.size(); ++k) {
            used[v[k]] = 1;
            parent[find(v[k])] = find(v[0]);
        }
    }
    uint32_t count = 0;
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        count += used[v] && find(v) == v;
    }
    return count;
}

uint64_t foldedEdges(const Mesh& mesh) {
    const Adjacency adj = buildAdjacency(mesh);
    uint64_t folded = 0;
    for (uint32_t e = 0; e < adj.edges.size(); ++e) {
        const auto faces = adj.facesAroundEdge(e);
        if (faces.size() == 2 && dot(polygonNormalTimesTwoArea(mesh, faces[0]),
                                     polygonNormalTimesTwoArea(mesh, faces[1])) < 0.0f) {
            ++folded;
        }
    }
    return folded;
}

struct Measure {
    uint32_t pieces = 0;
    uint64_t faces = 0, folded = 0, flipped = 0, boundary = 0, nonManifold = 0;
    double outMax = 0, outP999 = 0, backMax = 0; // relative to the diagonal
    uint64_t outFar = 0, backFar = 0;            // beyond 1 % of the diagonal
    std::vector<uint64_t> byPiece = std::vector<uint64_t>(64, 0);
};

const MeshPieces& findPiecesCached(const Mesh& source) {
    static const Mesh* last = nullptr;
    static MeshPieces pieces;
    if (last != &source) {
        pieces = findPieces(source);
        last = &source;
    }
    return pieces;
}

Measure measure(const Mesh& mesh, const Mesh& source, float diagonal) {
    Measure m;
    m.pieces = countPieces(mesh);
    m.faces = mesh.faceCount();
    m.folded = foldedEdges(mesh);
    const MeshStats stats = measureMesh(mesh);
    m.boundary = stats.boundaryEdges;
    m.nonManifold = stats.nonManifoldEdges;
    bake::SourceSurface s;
    std::string error;
    bake::buildSourceSurface(source, true, s, error);
    std::vector<float> d(mesh.vertexCount());
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        d[v] = closestPoint(*s.bvh, source, mesh.positions[v]).distance / diagonal;
        m.outFar += d[v] > 0.01f;
    }
    std::sort(d.begin(), d.end());
    if (!d.empty()) {
        m.outMax = d.back();
        m.outP999 = d[static_cast<std::size_t>(0.999 * (d.size() - 1))];
    }
    // Faces against the nearest source triangle's normal.
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        Vec3 c{};
        const auto v = mesh.faceVertices(f);
        for (uint32_t i : v) {
            c += mesh.positions[i];
        }
        c = c / static_cast<float>(v.size());
        const ClosestPoint cp = closestPoint(*s.bvh, source, c);
        const Vec3 a = source.positions[cp.triangle[0]], b = source.positions[cp.triangle[1]],
                   e = source.positions[cp.triangle[2]];
        const bool flip = dot(cross(b - a, e - a), polygonNormalTimesTwoArea(mesh, f)) < 0.0f;
        m.flipped += flip;
        if (flip) {
            ++m.byPiece[findPiecesCached(source).pieceOfVertex[cp.triangle[0]]];
        }
    }
    bake::SourceSurface t;
    bake::buildSourceSurface(mesh, true, t, error);
    for (uint32_t v = 0; v < source.vertexCount(); ++v) {
        const double x = closestPoint(*t.bvh, mesh, source.positions[v]).distance / diagonal;
        m.backMax = std::max(m.backMax, x);
        m.backFar += x > 0.01;
    }
    return m;
}

void print(const char* what, const Measure& m) {
    std::printf("%-22s faces %7llu pieces %3u folded %5llu flipped %5llu boundary %4llu nonmanifold %3llu | "
                "new->src max %.4f p999 %.4f far %5llu | src->new max %.4f far %5llu\n",
                what, (unsigned long long)m.faces, m.pieces, (unsigned long long)m.folded,
                (unsigned long long)m.flipped, (unsigned long long)m.boundary,
                (unsigned long long)m.nonManifold, m.outMax, m.outP999, (unsigned long long)m.outFar,
                m.backMax, (unsigned long long)m.backFar);
    std::printf("    flipped by source piece:");
    for (std::size_t p = 0; p < m.byPiece.size(); ++p) {
        if (m.byPiece[p] > 0) {
            std::printf(" %zu:%llu", p, (unsigned long long)m.byPiece[p]);
        }
    }
    std::printf("\n");
}

// The diagnostics' output folder (CUMADH_REMESH_DIAG_DIR); empty when not set.
std::filesystem::path diagnosticFolder() {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996) // getenv: read once, on the test's own thread
#endif
    const char* dir = std::getenv("CUMADH_REMESH_DIAG_DIR");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    return dir != nullptr && *dir != 0 ? std::filesystem::path(dir) : std::filesystem::path();
}

void run(const char* name, const MultiresMesh& skull, uint32_t target, const char* prefix) {
    RemeshSource source = takeSource(skull, kHighestLevel);
    const float diagonal = length(boundsOf(source.surface.positions).size());
    RemeshOptions options;
    options.targetFaces = target;
    const RemeshResult result = remeshSurface(source, options, {}, {});
    INFO(result.error);
    REQUIRE(result.ok);
    std::printf(
        "=== %s target %u: source level %zu faces %u; smoothing %u untangled %llu levels %u samples %llu "
        "fallbacks %llu\n",
        name, target, source.level, source.surface.faceCount(), result.report.smoothingSteps,
        (unsigned long long)result.report.untangledVertices, result.report.levels,
        (unsigned long long)result.report.samples, (unsigned long long)result.report.nearestFallbacks);
    print("source", measure(source.surface, source.surface, diagonal));
    for (std::size_t k = 0; k <= result.mesh->highestLevel(); ++k) {
        const std::string label = "level " + std::to_string(k);
        print(label.c_str(), measure(result.mesh->level(k), source.surface, diagonal));
    }
    if (prefix != nullptr) {
        std::string error;
        const std::filesystem::path dir = diagnosticFolder();
        io::saveObjFile(dir / (std::string(prefix) + "_base.obj"), result.mesh->level(0), error);
        io::saveObjFile(dir / (std::string(prefix) + "_top.obj"),
                        result.mesh->level(result.mesh->highestLevel()), error);
        io::saveObjFile(dir / (std::string(name) + "_source.obj"), source.surface, error);
    }
}

MultiresMesh loadSkull(uint32_t levels) {
    io::ObjReadResult read =
        io::loadObjFile(std::filesystem::path(CUMADH_ASSETS_DIR) / "starters" / "Skull.obj");
    REQUIRE(read.ok());
    MultiresMesh mesh(std::move(read.mesh));
    for (uint32_t k = 0; k < levels; ++k) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
    return mesh;
}

} // namespace

TEST_CASE("DIAG skull remesh", "[.skulldiag]") {
    if (diagnosticFolder().empty()) {
        SKIP("set CUMADH_REMESH_DIAG_DIR to the folder the diagnostics write to");
    }
    std::filesystem::create_directories(diagnosticFolder());
    const char* tag = "after";
#ifdef SKULL_BEFORE
    tag = "before";
#endif
    const MultiresMesh twoLevels = loadSkull(2);
    run("level2", twoLevels, 20000, (std::string(tag) + "_level2").c_str());
    const MultiresMesh starter = loadSkull(0);
    run("starter", starter, 20000, (std::string(tag) + "_starter").c_str());
    run("level2", twoLevels, 8000, nullptr);
    run("level2", twoLevels, 50000, nullptr);
}

TEST_CASE("DIAG skull render", "[.skullrender]") {
    const std::filesystem::path dir = diagnosticFolder();
    if (dir.empty() || !std::filesystem::is_directory(dir)) {
        SKIP("set CUMADH_REMESH_DIAG_DIR to the folder [.skulldiag] wrote its OBJs to");
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.path().extension() != ".obj") {
            continue;
        }
        const io::ObjReadResult read = io::loadObjFile(entry.path());
        REQUIRE(read.ok());
        const std::string stem = entry.path().stem().string();
        const auto render = [&](const char* name, remesh_test::View view) {
            CHECK(remesh_test::savePicture(dir / (stem + name), remesh_test::renderMesh(read.mesh, view))
                      .empty());
        };
        render("_face.png", {0.0f, -0.075f, 0.075f, 0.225f, 0.40f, 900});
        render("_nosemouth.png", {0.0f, -0.04f, 0.04f, 0.24f, 0.345f, 900});
        render("_rightside.png", {45.0f, -0.09f, 0.08f, 0.23f, 0.40f, 900});
    }
}
