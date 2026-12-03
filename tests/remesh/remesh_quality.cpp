#include "remesh_quality.h"

#include "core/math/bounds.h"
#include "core/math/parallel_for.h"
#include "core/math/ray.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/normals.h"
#include "core/mesh/raycast.h"
#include "core/multires/subdivision.h"
#include "io/obj.h"
#include "remesh/closest_point.h"
#include "remesh/mesh_cleanup.h"
#include "remesh_test_support.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <numeric>
#include <utility>

namespace cumadh::remesh_test {

namespace {

constexpr double kDegrees = 57.29577951308232;

Vec3 unitNormal(const Mesh& mesh, uint32_t face) {
    const Vec3 n = polygonNormalTimesTwoArea(mesh, face);
    const float l = length(n);
    return l > 0.0f ? n / l : Vec3{};
}

// The cosine below which two faces' normals differ by more than `degrees`.
float cosineOf(double degrees) { return static_cast<float>(std::cos(degrees / kDegrees)); }

// Edges (two faces each) whose normals differ by more than `degrees`.
template <typename Visit>
void forSharpEdges(const Mesh& mesh, const Adjacency& adj, double degrees, Visit&& visit) {
    const float limit = cosineOf(degrees);
    for (uint32_t e = 0; e < adj.edges.size(); ++e) {
        const auto faces = adj.facesAroundEdge(e);
        if (faces.size() == 2 && dot(unitNormal(mesh, faces[0]), unitNormal(mesh, faces[1])) < limit) {
            visit(e);
        }
    }
}

uint64_t foldedEdges(const Mesh& mesh, const Adjacency& adj) {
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

uint64_t flippedFaces(const QualitySource& source, const Mesh& mesh) {
    std::atomic<uint64_t> flipped{0};
    const Mesh& s = *source.mesh;
    parallelFor(mesh.faceCount(), 2048, [&](std::size_t begin, std::size_t end) {
        uint64_t local = 0;
        for (std::size_t f = begin; f < end; ++f) {
            const auto v = mesh.faceVertices(static_cast<uint32_t>(f));
            Vec3 c{};
            for (const uint32_t i : v) {
                c += mesh.positions[i];
            }
            c = c / static_cast<float>(v.size());
            const remesh::ClosestPoint cp = remesh::closestPoint(*source.surface.bvh, s, c);
            if (!cp.found) {
                continue;
            }
            const Vec3 a = s.positions[cp.triangle[0]];
            const Vec3 b = s.positions[cp.triangle[1]];
            const Vec3 e = s.positions[cp.triangle[2]];
            local +=
                dot(cross(b - a, e - a), polygonNormalTimesTwoArea(mesh, static_cast<uint32_t>(f))) < 0.0f;
        }
        flipped += local;
    });
    return flipped.load();
}

uint64_t creaseSpikes(const QualitySource& source, const Mesh& mesh, const Adjacency& adj) {
    std::vector<uint32_t> sharp;
    forSharpEdges(mesh, adj, kSpikeCreaseDegrees, [&](uint32_t e) { sharp.push_back(e); });
    uint64_t spikes = 0;
    std::vector<GatherHit> hits;
    for (const uint32_t e : sharp) {
        const Vec3 a = mesh.positions[adj.edges[e].v0];
        const Vec3 b = mesh.positions[adj.edges[e].v1];
        const remesh::ClosestPoint cp =
            remesh::closestPoint(*source.surface.bvh, *source.mesh, (a + b) * 0.5f);
        bool explained = false;
        if (cp.found) {
            hits.clear();
            source.surface.bvh->gather(*source.mesh, cp.point,
                                       static_cast<float>(kSpikeCreaseReach) * length(b - a), hits);
            for (const GatherHit& hit : hits) {
                if (source.creaseEnd[hit.vertex] != 0) {
                    explained = true;
                    break;
                }
            }
        }
        spikes += explained ? 0 : 1;
    }
    return spikes;
}

// Level `fine`'s vertices whose offset from `coarse` smoothed is a spike (see the header).
uint64_t offsetSpikes(const Mesh& coarse, const Mesh& fine, const Adjacency& fineAdj) {
    std::vector<Vec3> smoothed(fine.vertexCount());
    std::string error;
    if (!smoothInto(coarse, coarse.positions, smoothed, error)) {
        std::fprintf(stderr, "offset spikes not measured: %s\n", error.c_str());
        return 0;
    }
    std::vector<double> sum(fine.vertexCount(), 0.0);
    std::vector<uint32_t> count(fine.vertexCount(), 0);
    for (const Edge& edge : fineAdj.edges) {
        const double l = length(smoothed[edge.v1] - smoothed[edge.v0]);
        sum[edge.v0] += l;
        sum[edge.v1] += l;
        ++count[edge.v0];
        ++count[edge.v1];
    }
    uint64_t spikes = 0;
    for (uint32_t v = 0; v < fine.vertexCount(); ++v) {
        if (count[v] == 0) {
            continue;
        }
        const double offset = length(fine.positions[v] - smoothed[v]);
        spikes += offset > kSpikeOffsetRatio * sum[v] / count[v];
    }
    return spikes;
}

Mesh cageOf(const Mesh& base) {
    Mesh cage = base;
    for (int step = 0; step < 2; ++step) {
        SubdivisionResult finer = subdivide(cage, cage.positions);
        if (!finer.ok()) {
            break;
        }
        cage = std::move(finer.mesh);
    }
    return cage;
}

double volumePercent(const QualitySource& source, const Mesh& mesh) {
    if (source.volume == 0.0) {
        return 0.0;
    }
    return 100.0 * (cappedVolume(mesh) - source.volume) / std::fabs(source.volume);
}

} // namespace

QualitySource::QualitySource(const Mesh& surface) : mesh(&surface) {
    std::string error;
    if (!bake::buildSourceSurface(surface, true, this->surface, error)) {
        std::fprintf(stderr, "the source's BVH failed: %s\n", error.c_str());
    }
    diagonal = length(boundsOf(surface.positions).size());
    volume = cappedVolume(surface);
    creaseEnd.assign(surface.vertexCount(), 0);
    const Adjacency adj = buildAdjacency(surface);
    forSharpEdges(surface, adj, kSpikeCreaseDegrees, [&](uint32_t e) {
        creaseEnd[adj.edges[e].v0] = 1;
        creaseEnd[adj.edges[e].v1] = 1;
    });
    pieces = countPieces(surface);
    this->foldedEdges = remesh_test::foldedEdges(surface, adj);
}

uint32_t countPieces(const Mesh& mesh) {
    std::vector<uint32_t> parent(mesh.vertexCount());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto find = [&](uint32_t v) {
        while (parent[v] != v) {
            parent[v] = parent[parent[v]];
            v = parent[v];
        }
        return v;
    };
    std::vector<uint8_t> used(mesh.vertexCount(), 0);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const auto v = mesh.faceVertices(f);
        for (const uint32_t i : v) {
            used[i] = 1;
            parent[find(i)] = find(v[0]);
        }
    }
    uint32_t count = 0;
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        count += used[v] != 0 && find(v) == v;
    }
    return count;
}

double cappedVolume(const Mesh& mesh) {
    double volume = signedVolume(mesh);
    // Boundary half-edges (a -> b, as their one face runs), grouped into loops by the
    // vertices they share; each closed by triangles (centroid, b, a), which run against the
    // face so the cap faces the same way as the surface.
    const Adjacency adj = buildAdjacency(mesh);
    std::vector<std::pair<uint32_t, uint32_t>> border;
    for (uint32_t e = 0; e < adj.edges.size(); ++e) {
        const auto faces = adj.facesAroundEdge(e);
        if (faces.size() != 1) {
            continue;
        }
        const auto v = mesh.faceVertices(faces[0]);
        const uint32_t p = adj.edges[e].v0;
        const uint32_t q = adj.edges[e].v1;
        for (std::size_t k = 0; k < v.size(); ++k) {
            const uint32_t a = v[k];
            const uint32_t b = v[(k + 1) % v.size()];
            if ((a == p && b == q) || (a == q && b == p)) {
                border.emplace_back(a, b);
                break;
            }
        }
    }
    if (border.empty()) {
        return volume;
    }
    std::vector<uint32_t> parent(mesh.vertexCount());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto find = [&](uint32_t v) {
        while (parent[v] != v) {
            parent[v] = parent[parent[v]];
            v = parent[v];
        }
        return v;
    };
    for (const auto& [a, b] : border) {
        parent[find(a)] = find(b);
    }
    std::vector<Vec3> sum(mesh.vertexCount());
    std::vector<uint32_t> count(mesh.vertexCount(), 0);
    std::vector<uint8_t> counted(mesh.vertexCount(), 0);
    for (const auto& [a, b] : border) {
        for (const uint32_t v : {a, b}) {
            if (counted[v] == 0) {
                counted[v] = 1;
                sum[find(v)] += mesh.positions[v];
                ++count[find(v)];
            }
        }
    }
    for (const auto& [a, b] : border) {
        const uint32_t loop = find(a);
        const Vec3 c = sum[loop] / static_cast<float>(count[loop]);
        volume += static_cast<double>(dot(c, cross(mesh.positions[b], mesh.positions[a]))) / 6.0;
    }
    return volume;
}

Distances measureDistances(const QualitySource& source, const Mesh& mesh) {
    // The new mesh is sampled at its vertices and its face centroids: reprojection puts every
    // level vertex on the source, so only the faces between them show a shard across a fold.
    Mesh samples;
    samples.positions = mesh.positions;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const auto v = mesh.faceVertices(f);
        Vec3 c{};
        for (const uint32_t i : v) {
            c += mesh.positions[i];
        }
        samples.positions.push_back(c / static_cast<float>(v.size()));
    }
    const Deviation out = oneSidedDeviation(samples, *source.mesh);
    const Deviation back = oneSidedDeviation(*source.mesh, mesh);
    const double scale = 100.0 / source.diagonal;
    return {out.max * scale, out.mean * scale, back.max * scale, back.mean * scale};
}

RemeshQuality measureRemesh(const QualitySource& source, const MultiresMesh& mesh,
                            const std::vector<std::vector<Vec3>>& curves) {
    RemeshQuality q;
    q.levels = static_cast<uint32_t>(mesh.highestLevel());
    const Mesh& top = mesh.level(mesh.highestLevel());
    const Mesh& base = mesh.base();

    q.top.faces = top.faceCount();
    q.top.distance = measureDistances(source, top);
    q.top.volumePercent = volumePercent(source, top);
    const Mesh cage = cageOf(base);
    q.cage.faces = cage.faceCount();
    q.cage.distance = measureDistances(source, cage);
    q.cage.volumePercent = volumePercent(source, cage);

    for (std::size_t k = 0; k <= mesh.highestLevel(); ++k) {
        const Mesh& level = mesh.level(k);
        Adjacency adj = buildAdjacency(level);
        const uint64_t folded = foldedEdges(level, adj);
        const uint64_t flipped = flippedFaces(source, level);
        q.foldedAll += folded;
        q.foldedBeyondSource += folded > source.foldedEdges ? folded - source.foldedEdges : 0;
        q.flippedAll += flipped;
        if (k == mesh.highestLevel()) {
            q.foldedTop = folded;
            q.flippedTop = flipped;
        }
        q.creaseSpikes += creaseSpikes(source, level, adj);
        if (k > 0) {
            q.offsetSpikes += offsetSpikes(mesh.level(k - 1), level, adj);
        }
    }

    const remesh::MeshStats stats = remesh::measureMesh(base);
    q.baseFaces = stats.faces();
    q.quadShare = stats.quadFraction();
    q.nonManifoldEdges = stats.nonManifoldEdges;
    q.boundaryEdges = stats.boundaryEdges;
    q.piecesIn = source.pieces;
    q.sourceFolded = source.foldedEdges;
    q.piecesOut = countPieces(base);

    // Singular interior base vertices, and the guide measures.
    const Adjacency adj = buildAdjacency(base);
    std::vector<uint8_t> onBorder(base.vertexCount(), 0);
    std::vector<uint32_t> valence(base.vertexCount(), 0);
    for (uint32_t e = 0; e < adj.edges.size(); ++e) {
        ++valence[adj.edges[e].v0];
        ++valence[adj.edges[e].v1];
        if (adj.facesAroundEdge(e).size() != 2) {
            onBorder[adj.edges[e].v0] = 1;
            onBorder[adj.edges[e].v1] = 1;
        }
    }
    std::vector<uint32_t> singular;
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        if (valence[v] > 0 && onBorder[v] == 0 && valence[v] != 4) {
            singular.push_back(v);
        }
    }
    q.singularities = singular.size();
    if (!curves.empty() && base.faceCount() > 0) {
        const float band =
            0.5f * static_cast<float>(std::sqrt(areaOf(base) / static_cast<double>(base.faceCount())));
        const remesh::GuideField field(curves, 2.0f * band);
        q.guides.measured = true;
        q.guides.alignment = remesh::measureGuideAlignment(base, field, band);
        const remesh::GuideField near(curves, 4.0f * band);
        for (const uint32_t v : singular) {
            (near.nearest(base.positions[v]).found ? q.guides.singularitiesNear
                                                   : q.guides.singularitiesFar) += 1;
        }
    }
    return q;
}

std::vector<std::string> targetFailures(const RemeshQuality& q, const RemeshQuality* unguided, bool guided) {
    std::vector<std::string> failures;
    char line[200];
    const auto fail = [&](const char* format, double value, double limit) {
        std::snprintf(line, sizeof line, format, value, limit);
        failures.emplace_back(line);
    };
    if (q.top.distance.outMax >= kMaxDistancePercent) {
        fail("top new->source max %.3f %% >= %.1f %%", q.top.distance.outMax, kMaxDistancePercent);
    }
    if (q.top.distance.backMax >= kMaxDistancePercent) {
        fail("top source->new max %.3f %% >= %.1f %%", q.top.distance.backMax, kMaxDistancePercent);
    }
    if (std::fabs(q.top.volumePercent) >= kMaxVolumePercent) {
        fail("top volume change %.3f %%, limit %.1f %%", q.top.volumePercent, kMaxVolumePercent);
    }
    if (q.offsetSpikes + q.creaseSpikes > 0) {
        fail("spikes %.0f (offset) + %.0f (crease)", static_cast<double>(q.offsetSpikes),
             static_cast<double>(q.creaseSpikes));
    }
    if (q.foldedBeyondSource > 0) {
        std::snprintf(
            line, sizeof line,
            "folded edges %.0f over all levels (%.0f at the top), %.0f beyond the source's own %.0f "
            "per level",
            static_cast<double>(q.foldedAll), static_cast<double>(q.foldedTop),
            static_cast<double>(q.foldedBeyondSource), static_cast<double>(q.sourceFolded));
        failures.emplace_back(line);
    }
    if (q.flippedAll > 0) {
        fail("flipped faces %.0f over all levels (%.0f at the top)", static_cast<double>(q.flippedAll),
             static_cast<double>(q.flippedTop));
    }
    if (std::fabs(q.cage.volumePercent) >= kMaxCageVolumePercent) {
        fail("cage volume change %.3f %%, limit %.1f %%", q.cage.volumePercent, kMaxCageVolumePercent);
    }
    if (q.cage.distance.max() >= kMaxCageDistancePercent) {
        fail("cage max distance %.3f %% >= %.1f %%", q.cage.distance.max(), kMaxCageDistancePercent);
    }
    if (q.quadShare < kMinQuadShare) {
        fail("quad share %.4f < %.2f", q.quadShare, kMinQuadShare);
    }
    if (q.piecesOut != q.piecesIn) {
        fail("pieces %.0f out of %.0f in", static_cast<double>(q.piecesOut), static_cast<double>(q.piecesIn));
    }
    if (q.nonManifoldEdges > 0) {
        fail("non-manifold edges %.0f, limit %.0f", static_cast<double>(q.nonManifoldEdges), 0.0);
    }
    if (guided && q.guides.measured) {
        if (q.guides.alignment.meanDegrees > kMaxGuideDegrees) {
            fail("guide alignment %.2f deg > %.0f deg", q.guides.alignment.meanDegrees, kMaxGuideDegrees);
        }
        if (unguided != nullptr && unguided->singularities > 0) {
            const double ratio =
                static_cast<double>(q.singularities) / static_cast<double>(unguided->singularities);
            if (ratio > kMaxGuideSingularityRatio) {
                fail("singularities %.2f x those without guides > %.2f", ratio, kMaxGuideSingularityRatio);
            }
        }
    }
    return failures;
}

Mesh referenceSurface(const Mesh& source, uint32_t targetFaces, bool preserveSharpEdges, uint32_t& steps) {
    // As remesh.cpp's step 2: Catmull-Clark steps until the surface has the target's faces.
    Mesh surface = source;
    steps = 0;
    while (!preserveSharpEdges && steps < remesh::kMaxSmoothingSteps &&
           remesh::quadEquivalent(surface) < targetFaces) {
        SubdivisionResult finer = subdivide(surface, surface.positions);
        if (!finer.ok()) {
            break;
        }
        surface = std::move(finer.mesh);
        ++steps;
    }
    return surface;
}

std::optional<Mesh> loadStarter(const std::string& file, uint64_t minFaces, uint32_t& levelsAdded,
                                std::string& error) {
    levelsAdded = 0;
    io::ObjReadResult read =
        io::loadObjFile(std::filesystem::path(CUMADH_ASSETS_DIR) / "starters" / (file + ".obj"));
    if (!read.ok()) {
        error = read.error;
        return std::nullopt;
    }
    MultiresMesh mesh(std::move(read.mesh));
    while (mesh.level(mesh.highestLevel()).faceCount() < minFaces) {
        const AddLevelResult added = mesh.addLevel();
        if (added.status != AddLevelStatus::Added) {
            error = "adding a level failed: " + added.error;
            return std::nullopt;
        }
        ++levelsAdded;
    }
    return std::move(remesh::takeSource(mesh, remesh::kHighestLevel).surface);
}

namespace {

// A landmark loop: an ellipse in the XY plane about `centre`, radii rx and ry.
struct Loop {
    float x, y, rx, ry;
};
struct Line {
    float x, yTop, yBottom;
};
struct GuideSet {
    std::vector<Loop> loops;
    std::vector<Line> lines;
};

// Read off the starters (front and side renders of the OBJs with a 1 cm grid, 2026-12-03).
// Head.obj faces +Z: eyes at x +-0.033, y 0.767; the mouth's centre y 0.693, its corners at
// x +-0.027; the nose's base y 0.718; the chin y 0.66; the crown y 0.878.
// Skull.obj faces +Z: the orbits' centres x +-0.024, y 0.342 (openings about 0.036 by 0.029);
// the nasal opening x 0, y 0.30 to 0.33; the teeth y 0.262 to 0.284, x within +-0.031; the
// cranium's top y 0.447, the brow ridge y 0.36. Its centre line runs over the forehead only:
// below, it would dive into the nasal opening.
GuideSet guideSetOf(const std::string& starter) {
    if (starter == "Head") {
        return {{{0.033f, 0.767f, 0.022f, 0.015f},
                 {-0.033f, 0.767f, 0.022f, 0.015f},
                 {0.0f, 0.693f, 0.035f, 0.018f}},
                {{0.0f, 0.87f, 0.64f}}};
    }
    if (starter == "Skull") {
        return {{{0.0244f, 0.342f, 0.024f, 0.021f},
                 {-0.0244f, 0.342f, 0.024f, 0.021f},
                 {0.0f, 0.2735f, 0.033f, 0.02f}},
                {{0.0f, 0.44f, 0.365f}}};
    }
    return {};
}

} // namespace

std::vector<std::vector<Vec3>> starterGuideCurves(const std::string& starter, const QualitySource& source) {
    const GuideSet set = guideSetOf(starter);
    const Aabb bounds = boundsOf(source.mesh->positions);
    const float front = bounds.max.z + 0.1f * static_cast<float>(source.diagonal);
    const auto project = [&](float x, float y, std::vector<Vec3>& curve) {
        Ray ray;
        ray.origin = {x, y, front};
        ray.direction = {0.0f, 0.0f, -1.0f};
        if (const std::optional<RayHit> hit = source.surface.bvh->raycast(*source.mesh, ray)) {
            curve.push_back(hit->point);
        }
    };
    std::vector<std::vector<Vec3>> curves;
    constexpr int kLoopPoints = 64;
    constexpr int kLinePoints = 40;
    for (const Loop& loop : set.loops) {
        std::vector<Vec3> curve;
        for (int i = 0; i <= kLoopPoints; ++i) {
            const float a = 2.0f * 3.14159265f * static_cast<float>(i % kLoopPoints) / kLoopPoints;
            project(loop.x + loop.rx * std::cos(a), loop.y + loop.ry * std::sin(a), curve);
        }
        curves.push_back(std::move(curve));
    }
    for (const Line& line : set.lines) {
        std::vector<Vec3> curve;
        for (int i = 0; i <= kLinePoints; ++i) {
            project(line.x, line.yTop + (line.yBottom - line.yTop) * static_cast<float>(i) / kLinePoints,
                    curve);
        }
        curves.push_back(std::move(curve));
    }
    return curves;
}

} // namespace cumadh::remesh_test
