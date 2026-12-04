#include "remesh/reproject.h"

#include "bake/correspondence.h"
#include "core/math/parallel_for.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/freeze_mask.h"
#include "core/mesh/normals.h"
#include "remesh/closest_point.h"
#include "remesh/mesh_pieces.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace cumadh::remesh {

uint64_t quadEquivalent(const Mesh& mesh) {
    uint64_t halves = 0;
    for (const Face& face : mesh.faces) {
        halves += face.cornerCount >= 3 ? face.cornerCount - 2 : 0;
    }
    return (halves + 1) / 2;
}

namespace {

// The source surface, per piece (ADR-024 amendment "Per piece"): a vertex of the new mesh
// looks for the source only on the source piece its own piece came from, so a tooth's
// level cannot take the jaw's surface beside it. One piece: the source itself.
struct PieceSources {
    std::vector<Mesh> meshes;                  // empty: one piece, the source itself
    std::vector<bake::SourceSurface> surfaces; // per piece (or the one)
    // Per piece, per vertex: an end of a source edge sharper than kCreaseDegrees; built
    // the first time the spike guard asks about the piece.
    std::vector<std::optional<std::vector<uint8_t>>> creaseEnds;
    const Mesh& mesh(uint32_t piece, const Mesh& source) const {
        return meshes.empty() ? source : meshes[piece];
    }
};

// Per vertex of `mesh`, the label its piece has: the label of a vertex below `labelled`'s
// size in the same piece (a level's first vertices are the children of the level below's,
// in order, subdivision.h, so every piece of a level holds some).
std::vector<uint32_t> labelPieces(const Mesh& mesh, const std::vector<uint32_t>& labelled) {
    const MeshPieces pieces = findPieces(mesh);
    std::vector<uint32_t> labelOfPiece(pieces.count, 0);
    for (std::size_t v = std::min(labelled.size(), static_cast<std::size_t>(mesh.vertexCount())); v-- > 0;) {
        if (pieces.pieceOfVertex[v] != MeshPieces::kNoPiece) {
            labelOfPiece[pieces.pieceOfVertex[v]] = labelled[v];
        }
    }
    std::vector<uint32_t> labels(mesh.vertexCount(), 0);
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        if (pieces.pieceOfVertex[v] != MeshPieces::kNoPiece) {
            labels[v] = labelOfPiece[pieces.pieceOfVertex[v]];
        }
    }
    return labels;
}

// Which source piece each base vertex takes: per piece of the base, the source piece most of
// its vertices are nearest to.
std::vector<uint32_t> sourcePieceOfBase(const Mesh& base, const Mesh& source, const MeshPieces& sourcePieces,
                                        const LevelBvh& sourceBvh) {
    const MeshPieces basePieces = findPieces(base);
    std::vector<uint32_t> votes(static_cast<std::size_t>(basePieces.count) * sourcePieces.count, 0);
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        const uint32_t piece = basePieces.pieceOfVertex[v];
        const ClosestPoint nearest = closestPoint(sourceBvh, source, base.positions[v]);
        if (piece != MeshPieces::kNoPiece && nearest.found) {
            ++votes[static_cast<std::size_t>(piece) * sourcePieces.count +
                    sourcePieces.pieceOfVertex[nearest.triangle[0]]];
        }
    }
    std::vector<uint32_t> chosen(basePieces.count, 0);
    for (uint32_t p = 0; p < basePieces.count; ++p) {
        const auto first = votes.begin() + static_cast<std::ptrdiff_t>(p) * sourcePieces.count;
        chosen[p] = static_cast<uint32_t>(std::max_element(first, first + sourcePieces.count) - first);
    }
    std::vector<uint32_t> labels(base.vertexCount(), 0);
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        if (basePieces.pieceOfVertex[v] != MeshPieces::kNoPiece) {
            labels[v] = chosen[basePieces.pieceOfVertex[v]];
        }
    }
    return labels;
}

constexpr double kCreaseDegrees = 150.0; // as the quality measure's crease (remesh_quality.h)

std::vector<uint8_t> findCreaseEnds(const Mesh& mesh) {
    const Adjacency adjacency = buildAdjacency(mesh);
    const auto limit = static_cast<float>(std::cos(kCreaseDegrees * 3.14159265358979 / 180.0));
    std::vector<Vec3> normals(mesh.faceCount());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        normals[f] = normalize(polygonNormalTimesTwoArea(mesh, f));
    }
    std::vector<uint8_t> ends(mesh.vertexCount(), 0);
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
        if (faces.size() == 2 && dot(normals[faces[0]], normals[faces[1]]) < limit) {
            ends[adjacency.edges[e].v0] = ends[adjacency.edges[e].v1] = 1;
        }
    }
    return ends;
}

// Where each vertex of a new level may look for the source (the header's "Where a level
// vertex looks"): the mean and the spread of the points its parents found. A level's first
// `coarseCount` vertices are the children of the level below's vertices (subdivision.h), and
// each of its quads has one of them as a corner: the parents of an edge's child are the
// edge's ends, those of a face's child the face's corners, each met equally often around
// it, so the mean over the quads around a vertex is the mean of its parents.
void parentRegions(const Mesh& fine, uint32_t coarseCount, std::span<const Vec3> found,
                   std::span<const Vec3> smoothed, std::vector<Vec3>& centre, std::vector<float>& spread) {
    const uint32_t count = fine.vertexCount();
    centre.assign(count, Vec3{});
    spread.assign(count, 0.0f);
    std::vector<uint32_t> seen(count, 0);
    const auto forParents = [&](auto&& visit) {
        for (uint32_t f = 0; f < fine.faceCount(); ++f) {
            const std::span<const uint32_t> corners = fine.faceVertices(f);
            const auto parent =
                std::find_if(corners.begin(), corners.end(), [&](uint32_t v) { return v < coarseCount; });
            if (parent == corners.end()) {
                continue;
            }
            for (const uint32_t v : corners) {
                if (v >= coarseCount) {
                    visit(v, found[*parent]);
                }
            }
        }
    };
    forParents([&](uint32_t v, Vec3 p) {
        centre[v] += p;
        ++seen[v];
    });
    for (uint32_t v = 0; v < count; ++v) {
        if (v < coarseCount) {
            centre[v] = found[v];
        } else {
            centre[v] = seen[v] > 0 ? centre[v] / static_cast<float>(seen[v]) : smoothed[v];
        }
    }
    forParents([&](uint32_t v, Vec3 p) { spread[v] = std::max(spread[v], length(p - centre[v])); });
}

// Per vertex, the mean length of its edges at `positions`.
std::vector<float> edgeScale(const Adjacency& adjacency, std::span<const Vec3> positions) {
    std::vector<float> scale(positions.size(), 0.0f);
    for (uint32_t v = 0; v < positions.size(); ++v) {
        const std::span<const uint32_t> around = adjacency.verticesAroundVertex(v);
        float sum = 0.0f;
        for (const uint32_t n : around) {
            sum += length(positions[n] - positions[v]);
        }
        scale[v] = around.empty() ? 0.0f : sum / static_cast<float>(around.size());
    }
    return scale;
}

struct LevelSearch {
    uint64_t regionFallbacks = 0;
    uint64_t nearestFallbacks = 0;
};

// The unit normal of the source triangle a search found (zero for a degenerate one).
Vec3 hitNormal(const Mesh& mesh, const ClosestPoint& hit) {
    const Vec3 a = mesh.positions[hit.triangle[0]];
    const Vec3 n = cross(mesh.positions[hit.triangle[1]] - a, mesh.positions[hit.triangle[2]] - a);
    const float l = length(n);
    return l > 0.0f ? n / l : Vec3{};
}

// The fold repair (the header): the level's faces at `smoothed + offsets` that point against
// the source where their corners landed, their corners relaxed, at most kFlipRounds rounds.
// Returns the vertices relaxed.
uint64_t repairFlips(const Mesh& fine, const Adjacency& adjacency, std::span<const Vec3> smoothed,
                     std::span<const Vec3> sourceNormal, std::vector<Vec3>& offsets) {
    const uint32_t count = fine.vertexCount();
    std::vector<uint8_t> relaxed(count, 0);
    std::vector<uint8_t> flipped(fine.faceCount(), 0);
    std::vector<Vec3> next;
    for (uint32_t round = 0; round < kFlipRounds; ++round) {
        std::atomic<uint64_t> found = 0;
        parallelFor(fine.faceCount(), 4096, [&](std::size_t begin, std::size_t end) {
            uint64_t local = 0;
            for (std::size_t f = begin; f < end; ++f) {
                const std::span<const uint32_t> corners = fine.faceVertices(static_cast<uint32_t>(f));
                Vec3 normal{};
                Vec3 source{};
                for (std::size_t i = 0; i < corners.size(); ++i) {
                    const uint32_t a = corners[i];
                    const uint32_t b = corners[(i + 1) % corners.size()];
                    normal += cross(smoothed[a] + offsets[a], smoothed[b] + offsets[b]);
                    source += sourceNormal[a];
                }
                flipped[f] = dot(normal, source) < 0.0f ? 1 : 0;
                local += flipped[f];
            }
            found += local;
        });
        if (found.load() == 0) {
            break;
        }
        for (uint32_t f = 0; f < fine.faceCount(); ++f) {
            if (flipped[f] != 0) {
                for (const uint32_t v : fine.faceVertices(f)) {
                    relaxed[v] = 1;
                }
            }
        }
        // Every vertex relaxed so far moves to its neighbours' mean offset (all at once).
        next = offsets;
        parallelFor(count, 4096, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                const std::span<const uint32_t> around =
                    adjacency.verticesAroundVertex(static_cast<uint32_t>(v));
                if (relaxed[v] == 0 || around.empty()) {
                    continue;
                }
                Vec3 mean{};
                for (const uint32_t u : around) {
                    mean += offsets[u];
                }
                next[v] = mean / static_cast<float>(around.size());
            }
        });
        offsets.swap(next);
    }
    return static_cast<uint64_t>(std::count(relaxed.begin(), relaxed.end(), uint8_t{1}));
}

} // namespace

uint32_t automaticLevels(uint64_t baseFaces, uint64_t sourceQuads, uint32_t maxLevels) {
    uint32_t levels = 0;
    uint64_t faces = baseFaces;
    while (levels < maxLevels && faces < sourceQuads) {
        faces *= 4;
        ++levels;
    }
    return levels;
}

ReprojectResult reproject(Mesh base, const Mesh& source, const ReprojectSettings& settings,
                          const RemeshControl& control) {
    ReprojectResult result;
    bake::SourceSurface surface;
    if (!bake::buildSourceSurface(source, true, surface, result.error)) {
        return result;
    }
    // Per piece (above): each source piece's own surface, and each base vertex's piece.
    PieceSources pieces;
    std::vector<uint32_t> basePiece(base.vertexCount(), 0);
    const MeshPieces sourcePieces = findPieces(source);
    if (sourcePieces.count > 1) {
        basePiece = sourcePieceOfBase(base, source, sourcePieces, *surface.bvh);
        pieces.meshes.reserve(sourcePieces.count);
        pieces.surfaces.resize(sourcePieces.count);
        for (uint32_t p = 0; p < sourcePieces.count; ++p) {
            pieces.meshes.push_back(extractPiece(source, sourcePieces, p));
        }
        for (uint32_t p = 0; p < sourcePieces.count; ++p) {
            if (!bake::buildSourceSurface(pieces.meshes[p], true, pieces.surfaces[p], result.error)) {
                return result;
            }
        }
    } else {
        pieces.surfaces.push_back(std::move(surface));
    }
    pieces.creaseEnds.resize(pieces.surfaces.size());

    // The base's freeze mask, from the source's nearest points.
    base.freeze.clear();
    if (!source.freeze.empty()) {
        base.freeze.resize(base.vertexCount(), 0.0f);
        parallelFor(base.vertexCount(), 4096, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                const Mesh& own = pieces.mesh(basePiece[v], source);
                const ClosestPoint nearest =
                    closestPoint(*pieces.surfaces[basePiece[v]].bvh, own, base.positions[v]);
                if (nearest.found) {
                    const Vec3 w = nearest.barycentric;
                    base.freeze[v] = snapFreeze(own.freeze[nearest.triangle[0]] * w.x +
                                                own.freeze[nearest.triangle[1]] * w.y +
                                                own.freeze[nearest.triangle[2]] * w.z);
                }
            }
        });
    }
    const uint64_t baseFaces = base.faceCount();
    MultiresMesh mesh(std::move(base));
    result.wantedLevels =
        settings.levels
            ? *settings.levels
            : automaticLevels(baseFaces,
                              settings.sourceQuads != 0 ? settings.sourceQuads : quadEquivalent(source),
                              settings.maxLevels);

    // Progress by vertices: each level has about four times the one below.
    double total = 0.0;
    for (uint32_t k = 1; k <= result.wantedLevels; ++k) {
        total += static_cast<double>(baseFaces) * static_cast<double>(1ull << (2 * k));
    }
    double done = 0.0;
    const bool budgeted = settings.budget.cpuBytes != 0 || settings.budget.gpuBytes != 0;
    // The source points the level below found, per vertex (see the header): the base's are
    // found at level 1, the others are the level's final positions.
    std::vector<Vec3> found;
    for (uint32_t k = 1; k <= result.wantedLevels; ++k) {
        if (control.cancelled()) {
            result.cancelled = true;
            return result;
        }
        if (budgeted && !mesh.fitsBudget(settings.budget, nullptr, settings.heldElsewhere)) {
            result.limitedByMemory = true;
            break;
        }
        const uint32_t coarseCount = mesh.level(k - 1).vertexCount();
        LevelBuild build = mesh.buildNextLevel(false);
        if (!build.level) {
            result.error = "level " + std::to_string(k) + " could not be built: " + build.error;
            return result;
        }
        MultiresLevel& level = *build.level;
        const Mesh& fine = *level.mesh;
        const std::size_t count = fine.vertexCount();
        level.detail.resize(count);
        const std::vector<uint32_t> levelPiece =
            pieces.meshes.empty() ? std::vector<uint32_t>(count, 0) : labelPieces(fine, basePiece);
        const auto ownMesh = [&](std::size_t v) -> const Mesh& { return pieces.mesh(levelPiece[v], source); };
        const auto ownBvh = [&](std::size_t v) -> const LevelBvh& {
            return *pieces.surfaces[levelPiece[v]].bvh;
        };

        if (k == 1) {
            // The base's own source points: nearest its vertices, on a triangle facing their
            // children's way (a base vertex on a thin wall must not take the far side). Not
            // nearest the children: where the base is coarse for a thin part (an ear's rim),
            // its smoothed surface lies well inside, nearer the part's sides than its edge.
            found.resize(coarseCount);
            const Mesh& coarse = mesh.base();
            parallelFor(coarseCount, 4096, [&](std::size_t begin, std::size_t end) {
                for (std::size_t v = begin; v < end; ++v) {
                    const Vec3 p = coarse.positions[v];
                    const SurfaceRegion anywhere{p, std::numeric_limits<float>::max(),
                                                 level.frames[v].normal};
                    ClosestPoint nearest = regionClosest(ownBvh(v), ownMesh(v), p, anywhere);
                    if (!nearest.found) {
                        nearest = closestPoint(ownBvh(v), ownMesh(v), p);
                    }
                    found[v] = nearest.found ? nearest.point : p;
                }
            });
        }
        const Adjacency adjacency = buildAdjacency(fine);
        const std::vector<float> scale = edgeScale(adjacency, level.smoothed);
        std::vector<Vec3> centre;
        std::vector<float> spread;
        parentRegions(fine, coarseCount, found, level.smoothed, centre, spread);

        // Each vertex's source point, as an offset from its smoothed position.
        std::vector<Vec3> offsets(count);
        std::vector<Vec3> sourceNormal(count);
        std::atomic<uint64_t> regionFallbacks = 0;
        std::atomic<uint64_t> nearestFallbacks = 0;
        parallelFor(count, 4096, [&](std::size_t begin, std::size_t end) {
            if (control.cancelled()) {
                return;
            }
            LevelSearch local;
            for (std::size_t v = begin; v < end; ++v) {
                const Vec3 p = level.smoothed[v];
                const Vec3 n = level.frames[v].normal;
                const SurfaceRegion region{centre[v], spread[v] + kRegionSlack * scale[v], n};
                const float reach = length(p - centre[v]) + region.radius;
                Vec3 target = p;
                if (const ClosestPoint hit = regionHit(ownBvh(v), ownMesh(v), p, n, reach, region);
                    hit.found) {
                    target = hit.point;
                    sourceNormal[v] = hitNormal(ownMesh(v), hit);
                } else if (const ClosestPoint near = regionClosest(ownBvh(v), ownMesh(v), p, region);
                           near.found) {
                    target = near.point;
                    sourceNormal[v] = hitNormal(ownMesh(v), near);
                    ++local.regionFallbacks;
                } else if (const ClosestPoint nearest = closestPoint(ownBvh(v), ownMesh(v), p);
                           nearest.found) {
                    target = nearest.point;
                    sourceNormal[v] = hitNormal(ownMesh(v), nearest);
                    ++local.nearestFallbacks;
                }
                offsets[v] = target - p;
            }
            regionFallbacks += local.regionFallbacks;
            nearestFallbacks += local.nearestFallbacks;
        });
        if (control.cancelled()) {
            result.cancelled = true;
            return result;
        }

        // The spike guard (the header): flagged first, against the offsets as found, then
        // each flagged one replaced by its unflagged neighbours' mean.
        std::vector<uint8_t> spike(count, 0);
        parallelFor(count, 4096, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                const std::span<const uint32_t> around =
                    adjacency.verticesAroundVertex(static_cast<uint32_t>(v));
                if (around.empty()) {
                    continue;
                }
                Vec3 mean{};
                for (const uint32_t u : around) {
                    mean += offsets[u];
                }
                mean = mean / static_cast<float>(around.size());
                spike[v] = length(offsets[v]) > kSpikeLength * scale[v] ||
                           length(offsets[v] - mean) > kSpikeDeviation * scale[v];
            }
        });
        std::vector<GatherHit> gathered;
        uint64_t replaced = 0;
        std::vector<Vec3> guarded = offsets;
        for (uint32_t v = 0; v < count; ++v) {
            if (!spike[v]) {
                continue;
            }
            // Where the source has a crease that sharp near, the offset follows it: not a spike.
            const uint32_t piece = levelPiece[v];
            std::optional<std::vector<uint8_t>>& creases = pieces.creaseEnds[piece];
            if (!creases) {
                creases = findCreaseEnds(ownMesh(v));
            }
            gathered.clear();
            ownBvh(v).gather(ownMesh(v), level.smoothed[v] + offsets[v], kCreaseReach * scale[v], gathered);
            if (std::any_of(gathered.begin(), gathered.end(),
                            [&](const GatherHit& hit) { return (*creases)[hit.vertex] != 0; })) {
                spike[v] = 0;
                continue;
            }
            Vec3 mean{};
            uint32_t kept = 0;
            for (const uint32_t u : adjacency.verticesAroundVertex(v)) {
                if (!spike[u]) {
                    mean += offsets[u];
                    ++kept;
                }
            }
            Vec3 offset = kept > 0 ? mean / static_cast<float>(kept) : Vec3{};
            if (const float longest = kSpikeLength * scale[v]; length(offset) > longest) {
                offset = offset * (longest / length(offset));
            }
            guarded[v] = offset;
            ++replaced;
        }
        result.flipsRepaired += repairFlips(fine, adjacency, level.smoothed, sourceNormal, guarded);
        std::vector<Vec3>& positions = level.mesh->positions;
        for (uint32_t v = 0; v < count; ++v) {
            level.detail[v] = level.frames[v].toLocal(guarded[v]);
            positions[v] = levelFinal(level, v);
        }
        found.assign(positions.begin(), positions.end());

        result.samples += count;
        result.regionFallbacks += regionFallbacks.load();
        result.nearestFallbacks += nearestFallbacks.load();
        result.spikes += replaced;
        mesh.commitLevel(std::move(level));
        std::string error;
        if (!mesh.updateThrough(k, &error)) {
            result.error = "level " + std::to_string(k) + " could not be rebuilt: " + error;
            return result;
        }
        result.levels = k;
        done += static_cast<double>(baseFaces) * static_cast<double>(1ull << (2 * k));
        control.report(total > 0.0 ? 0.95 * done / total : 0.95);
    }
    if (control.cancelled()) {
        result.cancelled = true;
        return result;
    }
    std::string error;
    if (!mesh.setActiveLevel(mesh.highestLevel(), &error)) {
        result.error = "the new mesh's top level could not be shown: " + error;
        return result;
    }
    control.report(1.0);
    result.mesh = std::move(mesh);
    result.ok = true;
    return result;
}

} // namespace cumadh::remesh
