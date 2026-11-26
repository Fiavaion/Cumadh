// The BVH over base faces and its per-level cut (core/bvh, ADR-009): raycast and gather
// against brute force, the numbering and neighbour invariants partial GPU updates rely
// on, refitting after edits, and the median split.

#include "core/bvh/base_bvh.h"
#include "core/bvh/bvh_test_meshes.h"
#include "core/bvh/level_bvh.h"
#include "core/math/bounds.h"
#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"
#include "core/mesh/raycast.h"
#include "core/multires/multires_mesh.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <vector>

using cumadh::BaseBvh;
using cumadh::GatherHit;
using cumadh::LevelBvh;
using cumadh::Mesh;
using cumadh::MultiresMesh;
using cumadh::Ray;
using cumadh::RayHit;
using cumadh::Vec3;

namespace {

// Every face, every fan triangle, the same tie-break as LevelBvh::raycast (the first of
// equally near hits in face and fan order wins).
std::optional<RayHit> bruteForceRaycast(const Mesh& mesh, const Ray& ray) {
    std::optional<RayHit> best;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (uint32_t i = 1; i + 1 < v.size(); ++i) {
            const cumadh::TriangleHit hit = cumadh::intersectTriangle(
                ray, mesh.positions[v[0]], mesh.positions[v[i]], mesh.positions[v[i + 1]]);
            if (hit.distance > 0.0f && (!best || hit.distance < best->distance)) {
                best = RayHit{hit.distance,
                              ray.origin + ray.direction * hit.distance,
                              f,
                              {v[0], v[i], v[i + 1]},
                              {1.0f - hit.u - hit.v, hit.u, hit.v}};
            }
        }
    }
    return best;
}

std::vector<GatherHit> bruteForceGather(const Mesh& mesh, Vec3 centre, float radius) {
    std::vector<uint8_t> used(mesh.positions.size(), 0);
    for (const uint32_t v : mesh.corners) {
        used[v] = 1;
    }
    std::vector<GatherHit> hits;
    for (uint32_t v = 0; v < mesh.positions.size(); ++v) {
        const Vec3 d = mesh.positions[v] - centre;
        if (used[v] != 0 && dot(d, d) <= radius * radius) {
            hits.push_back({v, std::sqrt(dot(d, d))});
        }
    }
    return hits;
}

void sortByVertex(std::vector<GatherHit>& hits) {
    std::sort(hits.begin(), hits.end(),
              [](const GatherHit& a, const GatherHit& b) { return a.vertex < b.vertex; });
}

// Rays from a sphere around the mesh towards random points of its box (most hit, some
// graze), plus rays in random directions from inside the box.
std::vector<Ray> randomRays(const Mesh& mesh, std::mt19937& random, int count) {
    const cumadh::Aabb box = cumadh::boundsOf(mesh.positions);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::normal_distribution<float> gauss(0.0f, 1.0f);
    const auto inBox = [&] {
        const Vec3 s = box.size();
        return box.min + Vec3{s.x * unit(random), s.y * unit(random), s.z * unit(random)};
    };
    const auto direction = [&] {
        return cumadh::normalize(Vec3{gauss(random), gauss(random), gauss(random)});
    };
    std::vector<Ray> rays;
    for (int i = 0; i < count; ++i) {
        if (i % 4 == 3) {
            rays.push_back({inBox(), direction()});
        } else {
            const Vec3 origin = box.center() + direction() * (box.radius() * 3.0f);
            rays.push_back({origin, cumadh::normalize(inBox() - origin)});
        }
    }
    return rays;
}

// `aimed` is the share of rays that must hit (they are aimed at the mesh's box).
void checkRaycasts(const LevelBvh& bvh, const Mesh& mesh, std::mt19937& random, int count,
                   double aimed = 0.5) {
    int hits = 0;
    for (const Ray& ray : randomRays(mesh, random, count)) {
        const std::optional<RayHit> expected = bruteForceRaycast(mesh, ray);
        const std::optional<RayHit> actual = bvh.raycast(mesh, ray);
        REQUIRE(actual.has_value() == expected.has_value());
        if (expected) {
            ++hits;
            CHECK(actual->face == expected->face);
            CHECK(actual->distance == expected->distance);
            CHECK(actual->triangle == expected->triangle);
            CHECK(actual->barycentric == expected->barycentric);
            CHECK(actual->point == expected->point);
        }
    }
    CHECK(hits > static_cast<int>(count * aimed));
}

void checkGathers(const LevelBvh& bvh, const Mesh& mesh, std::mt19937& random, int count) {
    const cumadh::Aabb box = cumadh::boundsOf(mesh.positions);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    std::size_t found = 0;
    for (int i = 0; i < count; ++i) {
        const Vec3 s = box.size();
        const Vec3 centre = box.min + Vec3{s.x * unit(random), s.y * unit(random), s.z * unit(random)};
        const float radius = box.radius() * (i % 3 == 0 ? 0.02f : 0.25f) * unit(random);
        std::vector<GatherHit> expected = bruteForceGather(mesh, centre, radius);
        std::vector<GatherHit> actual;
        bvh.gather(mesh, centre, radius, actual);
        sortByVertex(actual);
        CHECK(actual == expected);
        found += expected.size();
    }
    CHECK(found > 0);
}

// A level and its BVH with small leaves, so the tree has depth.
struct Level {
    MultiresMesh multires;
    std::shared_ptr<const BaseBvh> base;
    std::shared_ptr<LevelBvh> bvh;
};

Level levelOf(Mesh baseMesh, int levels, uint32_t leafFaces) {
    Level level{MultiresMesh(std::move(baseMesh)), nullptr, nullptr};
    for (int k = 0; k < levels; ++k) {
        REQUIRE(level.multires.addLevel().status == cumadh::AddLevelStatus::Added);
    }
    level.base = std::make_shared<const BaseBvh>(level.multires.base());
    level.bvh = LevelBvh::build(level.base, level.multires.base(), level.multires.active(),
                                level.multires.activeLevel(), leafFaces);
    REQUIRE(level.bvh);
    return level;
}

} // namespace

TEST_CASE("BVH: raycast equals brute force on random rays", "[core][bvh]") {
    std::mt19937 random(12345);
    for (const cumadh::test::NamedMesh& named : cumadh::test::manifoldMeshes()) {
        for (const int levels : {0, 1, 2}) {
            for (const uint32_t leafFaces : {1u, 16u, LevelBvh::kDefaultLeafFaces}) {
                INFO(named.name << ", level " << levels << ", leaves of " << leafFaces << " faces");
                const Level level = levelOf(named.mesh, levels, leafFaces);
                checkRaycasts(*level.bvh, level.multires.active(), random, 300);
            }
        }
    }
}

TEST_CASE("BVH: gather equals brute force", "[core][bvh]") {
    std::mt19937 random(777);
    for (const cumadh::test::NamedMesh& named : cumadh::test::manifoldMeshes()) {
        for (const int levels : {0, 2}) {
            for (const uint32_t leafFaces : {1u, 16u, LevelBvh::kDefaultLeafFaces}) {
                INFO(named.name << ", level " << levels << ", leaves of " << leafFaces << " faces");
                const Level level = levelOf(named.mesh, levels, leafFaces);
                checkGathers(*level.bvh, level.multires.active(), random, 100);
            }
        }
    }
}

TEST_CASE("BVH: a hit on a shared edge goes to the lower face, whatever the traversal", "[core][bvh]") {
    // Two triangles sharing the diagonal of the unit square; a ray straight down onto
    // the diagonal hits both at the same distance. Face 0's centroid lies further along
    // x, so the median split ranks face 1 first and the search meets it first.
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    mesh.addFace({0, 1, 2}); // face 0: the lower-right triangle
    mesh.addFace({2, 3, 0}); // face 1: the upper-left one
    MultiresMesh multires(mesh);
    REQUIRE(multires.levelBvh(0)->baseFaceOfRank(0) == 1);
    const std::optional<RayHit> hit = multires.raycast(Ray{{0.5f, 0.5f, 3}, {0, 0, -1}});
    REQUIRE(hit);
    CHECK(hit->face == 0);
    CHECK(hit->distance == 3.0f);
    CHECK(bruteForceRaycast(mesh, Ray{{0.5f, 0.5f, 3}, {0, 0, -1}})->face == 0);
}

TEST_CASE("BVH: nearest face, back faces, misses (tumble on object)", "[core][bvh]") {
    // Two squares facing +Z, one at z = 0 and one behind it at z = -2.
    Mesh mesh;
    mesh.positions = {{-1, -1, 0},  {1, -1, 0},  {1, 1, 0},  {-1, 1, 0},
                      {-1, -1, -2}, {1, -1, -2}, {1, 1, -2}, {-1, 1, -2}};
    mesh.addFace({0, 1, 2, 3});
    mesh.addFace({4, 5, 6, 7});
    const MultiresMesh multires(mesh);

    const std::optional<RayHit> front = multires.raycast(Ray{{0.5f, 0.25f, 5}, {0, 0, -1}});
    REQUIRE(front);
    CHECK(front->face == 0);
    CHECK(front->distance == 5.0f);
    CHECK(front->point == Vec3{0.5f, 0.25f, 0});
    const Vec3 w = front->barycentric;
    CHECK(std::fabs(w.x + w.y + w.z - 1.0f) < 1e-6f);

    // From between the squares, looking +Z: the back of the first one.
    const std::optional<RayHit> fromBehind = multires.raycast(Ray{{0, 0, -1}, {0, 0, 1}});
    REQUIRE(fromBehind);
    CHECK(fromBehind->face == 0);
    CHECK(fromBehind->distance == 1.0f);

    CHECK_FALSE(multires.raycast(Ray{{1.5f, 0, 5}, {0, 0, -1}}));
    CHECK_FALSE(multires.raycast(Ray{{0, 0, 1}, {1, 0, 0}})); // parallel
    CHECK_FALSE(MultiresMesh(Mesh{}).raycast(Ray{{0, 0, 1}, {0, 0, -1}}));
}

TEST_CASE("BVH: every vertex has one owner, leaves own slot ranges, neighbours cover faces", "[core][bvh]") {
    for (const cumadh::test::NamedMesh& named : cumadh::test::manifoldMeshes()) {
        for (const int levels : {0, 1, 2}) {
            INFO(named.name << ", level " << levels);
            const Level level = levelOf(named.mesh, levels, 8);
            const LevelBvh& bvh = *level.bvh;
            const Mesh& mesh = level.multires.active();
            REQUIRE(bvh.vertexCount() == mesh.vertexCount());
            REQUIRE(bvh.leaves().size() > 1);

            // Slots are a permutation, and the leaves tile [0, ownedSlotCount()).
            std::vector<uint32_t> seen(mesh.vertexCount(), 0);
            for (uint32_t s = 0; s < bvh.vertexCount(); ++s) {
                REQUIRE(bvh.slotOf(bvh.slotVertex()[s]) == s);
                ++seen[bvh.slotVertex()[s]];
            }
            CHECK(std::all_of(seen.begin(), seen.end(), [](uint32_t n) { return n == 1; }));
            uint32_t nextSlot = 0;
            for (uint32_t l = 0; l < bvh.leaves().size(); ++l) {
                const LevelBvh::Leaf& leaf = bvh.leaves()[l];
                CHECK(leaf.slotBegin == nextSlot);
                nextSlot = leaf.slotEnd;
                for (uint32_t s = leaf.slotBegin; s < leaf.slotEnd; ++s) {
                    CHECK(bvh.leafOfVertex(bvh.slotVertex()[s]) == l);
                }
            }
            CHECK(nextSlot == bvh.ownedSlotCount());

            // Face runs cover every face once; every vertex a leaf's face uses is owned
            // by that leaf or a neighbour, and any two owners in one face are neighbours.
            std::vector<uint32_t> faceSeen(mesh.faceCount(), 0);
            for (uint32_t l = 0; l < bvh.leaves().size(); ++l) {
                const LevelBvh::Leaf& leaf = bvh.leaves()[l];
                const std::span<const uint32_t> around = bvh.neighbours(l);
                const auto isNeighbour = [&around](uint32_t other) {
                    return std::find(around.begin(), around.end(), other) != around.end();
                };
                for (uint32_t cell = leaf.cellBegin; cell < leaf.cellEnd; ++cell) {
                    const cumadh::FaceRun run = bvh.faceRun(cell);
                    for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                        ++faceSeen[f];
                        for (const uint32_t v : mesh.faceVertices(f)) {
                            const uint32_t owner = bvh.leafOfVertex(v);
                            CHECK((owner == l || isNeighbour(owner)));
                            for (const uint32_t u : mesh.faceVertices(f)) {
                                const uint32_t other = bvh.leafOfVertex(u);
                                if (other != owner) {
                                    const std::span<const uint32_t> ownerAround = bvh.neighbours(owner);
                                    CHECK(std::find(ownerAround.begin(), ownerAround.end(), other) !=
                                          ownerAround.end());
                                }
                            }
                        }
                    }
                }
            }
            CHECK(std::all_of(faceSeen.begin(), faceSeen.end(), [](uint32_t n) { return n == 1; }));
        }
    }
}

TEST_CASE("BVH: after moving vertices the boxes are refit and queries stay exact", "[core][bvh]") {
    std::mt19937 random(99);
    MultiresMesh mesh(cumadh::makeQuadSphere(4));
    REQUIRE(mesh.addLevel().status == cumadh::AddLevelStatus::Added);
    REQUIRE(mesh.addLevel().status == cumadh::AddLevelStatus::Added);
    REQUIRE(mesh.levelBvh(2) != nullptr);
    const Mesh& level = mesh.active();

    // Pull a patch of vertices far out along +X (a spike no old box contains).
    std::vector<uint32_t> moved;
    std::vector<Vec3> positions;
    for (uint32_t v = 0; v < level.vertexCount(); ++v) {
        const Vec3 p = level.positions[v];
        if (p.x > 0.9f) {
            moved.push_back(v);
            positions.push_back(p + Vec3{1.5f, 0.0f, 0.0f} * (p.x - 0.9f) * 10.0f);
        }
    }
    REQUIRE(moved.size() > 3);
    REQUIRE(mesh.setPositions(2, moved, positions));
    CHECK_FALSE(mesh.levelBvh(2)->takeDirtyLeaves().empty());

    checkRaycasts(*mesh.levelBvh(2), mesh.active(), random, 300);
    checkGathers(*mesh.levelBvh(2), mesh.active(), random, 100);
    // Rays at the spike's tip, which only the refit boxes contain.
    for (const uint32_t v : moved) {
        const Vec3 tip = mesh.active().positions[v];
        const Ray ray{tip + Vec3{0.0f, 0.0f, 3.0f}, {0.0f, 0.0f, -1.0f}};
        const std::optional<RayHit> expected = bruteForceRaycast(mesh.active(), ray);
        const std::optional<RayHit> actual = mesh.raycast(ray);
        REQUIRE(actual.has_value() == expected.has_value());
        if (expected) {
            CHECK(actual->face == expected->face);
        }
    }
}

TEST_CASE("BVH: moving a vertex refits the boxes of the neighbour leaves whose faces use it", "[core][bvh]") {
    // Leaves of 4 faces, so the faces around a vertex fall in several leaves.
    std::mt19937 random(5);
    Level level = levelOf(cumadh::makeQuadSphere(4), 1, 4);
    Mesh mesh = level.multires.active();
    LevelBvh& bvh = *level.bvh;
    // Pull every tenth vertex far out along its position: spikes whose faces reach well
    // outside every old box, in the owner's leaf and in its neighbours'.
    std::vector<uint32_t> moved;
    for (uint32_t v = 0; v < mesh.vertexCount(); v += 10) {
        mesh.positions[v] = mesh.positions[v] * 1.8f;
        moved.push_back(v);
    }
    bvh.verticesMoved(mesh, moved);
    // Rays aimed at points on the spikes' faces, a third of the way up each edge.
    int checked = 0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> corners = mesh.faceVertices(f);
        for (std::size_t i = 0; i < corners.size(); ++i) {
            if (mesh.positions[corners[i]] == level.multires.active().positions[corners[i]]) {
                continue; // not a spike
            }
            const Vec3 target =
                (mesh.positions[corners[i]] + mesh.positions[corners[(i + 1) % corners.size()]] * 2.0f +
                 mesh.positions[corners[(i + 2) % corners.size()]] * 2.0f) /
                5.0f;
            const Ray ray{target * 3.0f, cumadh::normalize(target * -1.0f)};
            const std::optional<RayHit> expected = bruteForceRaycast(mesh, ray);
            const std::optional<RayHit> actual = bvh.raycast(mesh, ray);
            REQUIRE(actual.has_value() == expected.has_value());
            if (expected) {
                CHECK(actual->face == expected->face);
                CHECK(actual->distance == expected->distance);
            }
            ++checked;
        }
    }
    CHECK(checked > 100);
    checkRaycasts(bvh, mesh, random, 200, 0.25); // the spikes make the box mostly empty
    checkGathers(bvh, mesh, random, 50);
}

TEST_CASE("BVH: any number of threads builds the same BVH", "[core][bvh]") {
    // Large enough (> 65 536 faces) that the automatic count would use several threads.
    const Mesh base = cumadh::makeTorus(150, 120, 1.0f, 0.35f);
    MultiresMesh multires(base);
    REQUIRE(multires.addLevel().status == cumadh::AddLevelStatus::Added);
    const auto one = std::make_shared<const BaseBvh>(base, 1);
    const auto many = std::make_shared<const BaseBvh>(base, 8);
    for (uint32_t rank = 0; rank < base.faceCount(); ++rank) {
        REQUIRE(one->faceOfRank(rank) == many->faceOfRank(rank));
    }
    for (const std::size_t k : {std::size_t{0}, std::size_t{1}}) {
        INFO("level " << k);
        const Mesh& level = multires.level(k);
        const std::shared_ptr<LevelBvh> a = LevelBvh::build(one, base, level, k, 64, 1);
        const std::shared_ptr<LevelBvh> b = LevelBvh::build(many, base, level, k, 64, 8);
        REQUIRE((a && b));
        CHECK(std::equal(a->slotVertex().begin(), a->slotVertex().end(), b->slotVertex().begin()));
        REQUIRE(a->leaves().size() == b->leaves().size());
        for (uint32_t l = 0; l < a->leaves().size(); ++l) {
            CHECK(a->leaves()[l].slotBegin == b->leaves()[l].slotBegin);
            CHECK(a->leaves()[l].cellEnd == b->leaves()[l].cellEnd);
            const std::span<const uint32_t> na = a->neighbours(l);
            const std::span<const uint32_t> nb = b->neighbours(l);
            CHECK(std::equal(na.begin(), na.end(), nb.begin(), nb.end()));
        }
        REQUIRE(a->nodes().size() == b->nodes().size());
        for (std::size_t n = 0; n < a->nodes().size(); ++n) {
            CHECK(a->nodes()[n].bounds.min == b->nodes()[n].bounds.min);
            CHECK(a->nodes()[n].bounds.max == b->nodes()[n].bounds.max);
        }
    }
}

TEST_CASE("BVH: the base order is a median split along the longest axis", "[core][bvh]") {
    const Mesh mesh = cumadh::makeTorus(24, 12, 1.0f, 0.35f);
    const BaseBvh bvh(mesh);
    const BaseBvh again(mesh);
    std::vector<Vec3> centroids(mesh.faceCount());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        Vec3 sum;
        for (const uint32_t v : mesh.faceVertices(f)) {
            sum += mesh.positions[v];
        }
        centroids[f] = sum / 4.0f;
    }
    // Deterministic, a permutation, and at every inner node of the top of the tree
    // the two halves are separated along the axis their box is longest in.
    for (uint32_t rank = 0; rank < mesh.faceCount(); ++rank) {
        CHECK(bvh.faceOfRank(rank) == again.faceOfRank(rank));
        CHECK(bvh.rankOfFace(bvh.faceOfRank(rank)) == rank);
    }
    std::vector<std::pair<uint32_t, uint32_t>> pending{{0u, mesh.faceCount()}};
    int checked = 0;
    while (!pending.empty() && checked < 63) {
        const auto [begin, end] = pending.front();
        pending.erase(pending.begin());
        cumadh::Aabb box;
        for (uint32_t r = begin; r < end; ++r) {
            box.extend(centroids[bvh.faceOfRank(r)]);
        }
        const Vec3 size = box.size();
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const auto along = [axis](Vec3 p) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; };
        const uint32_t split = BaseBvh::splitPoint(begin, end);
        float lowMax = -std::numeric_limits<float>::max();
        float highMin = std::numeric_limits<float>::max();
        for (uint32_t r = begin; r < split; ++r) {
            lowMax = std::max(lowMax, along(centroids[bvh.faceOfRank(r)]));
        }
        for (uint32_t r = split; r < end; ++r) {
            highMin = std::min(highMin, along(centroids[bvh.faceOfRank(r)]));
        }
        CHECK(lowMax <= highMin);
        ++checked;
        pending.emplace_back(begin, split);
        pending.emplace_back(split, end);
    }
    CHECK(checked == 63);
}

// TD-006 (ADR-009 amended): on a dense level a base face's faces are cut into cells, so
// no leaf holds more than maxLeafFaces faces, and a small edit's patch carries a few
// cells, not every face of its base face.
TEST_CASE("BVH: dense levels cut base faces into cells no larger than a leaf", "[core][bvh]") {
    MultiresMesh multires(cumadh::makeQuadSphere(2)); // 24 quads
    for (int k = 0; k < 4; ++k) {
        REQUIRE(multires.addLevel().status == cumadh::AddLevelStatus::Added);
    }
    const auto base = std::make_shared<const BaseBvh>(multires.base());
    const Mesh& level = multires.level(4); // 64 x 4 = 256 faces per base face
    CHECK(LevelBvh::cellFaces(256, 4, 16) == 16);
    CHECK(LevelBvh::cellFaces(256, 4, 20) == 16);    // a power of 4
    CHECK(LevelBvh::cellFaces(256, 4, 1024) == 256); // whole base faces
    CHECK(LevelBvh::cellFaces(4, 1, 1) == 1);
    CHECK(LevelBvh::cellCount(multires.base(), 4, 16) == 24 * 16);

    const std::shared_ptr<LevelBvh> bvh = LevelBvh::build(base, multires.base(), level, 4, 16);
    REQUIRE(bvh);
    CHECK(bvh->cellCount() == 24 * 16);
    CHECK(bvh->leaves().size() == 24 * 16);
    uint32_t largest = 0;
    for (const LevelBvh::Leaf& leaf : bvh->leaves()) {
        uint32_t faces = 0;
        for (uint32_t cell = leaf.cellBegin; cell < leaf.cellEnd; ++cell) {
            faces += bvh->faceRun(cell).count;
        }
        largest = std::max(largest, faces);
    }
    CHECK(largest == 16);

    // One vertex moved inside a cell: its leaf and the cells around it, not the base face.
    uint32_t inner = 0;
    while (inner < level.vertexCount() && (bvh->leafOfVertex(inner) == LevelBvh::kNoIndex ||
                                           bvh->neighbours(bvh->leafOfVertex(inner)).size() != 8)) {
        ++inner;
    }
    REQUIRE(inner < level.vertexCount());
    const uint32_t leaf = bvh->leafOfVertex(inner);
    uint32_t carried = bvh->leaves()[leaf].slotEnd - bvh->leaves()[leaf].slotBegin;
    for (const uint32_t around : bvh->neighbours(leaf)) {
        carried += bvh->leaves()[around].slotEnd - bvh->leaves()[around].slotBegin;
    }
    const uint32_t perBaseFace = level.vertexCount() / 24;
    INFO("vertex " << inner << ": " << carried << " vertices carried, about " << perBaseFace
                   << " per base face");
    CHECK(carried < perBaseFace);
}
