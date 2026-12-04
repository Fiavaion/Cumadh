#include "remesh/remesh_piece.h"

#include "bake/correspondence.h"
#include "core/math/parallel_for.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/normals.h"
#include "remesh/bridges.h"
#include "remesh/cage_fit.h"
#include "remesh/closest_point.h"
#include "remesh/decimate.h"
#include "remesh/frozen_border.h"
#include "remesh/guide_field.h"
#include "remesh/remesh_density.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cumadh::remesh {
namespace {

// Guide curves (RemeshOptions::guideCurves, ADR-026, amended by the remesh rework's R5):
// resampled to a quarter of a quad and smoothed (smoothGuideCurves), then orientation
// constraints (FieldConstraints::guides) pulling the finest levels' field along them, firmest
// within half a quad of a curve and easing out at two quads; and, with guideDensity
// above 1, that much more density wanted along the curves, eased from the curve out to two
// quads (adaptive density, which this turns on). With symmetry only one half is remeshed: a
// curve on the other half is mirrored onto it.
void applyGuides(const Mesh& tri, const RemeshOptions& options, uint32_t targetFaces,
                 QuadRemeshInput& input) {
    const auto side = static_cast<float>(std::sqrt(surfaceArea(tri) / static_cast<double>(targetFaces)));
    std::vector<std::vector<Vec3>> curves = smoothGuideCurves(options.guideCurves, 0.25f * side);
    if (options.symmetry) {
        for (std::size_t c = 0, count = curves.size(); c < count; ++c) {
            std::vector<Vec3> mirrored = curves[c];
            for (Vec3& p : mirrored) {
                p = options.symmetry->reflect(p);
            }
            curves.push_back(std::move(mirrored));
        }
    }
    input.constraints.guideBand = 0.5f * side;
    input.constraints.guideReach = 2.0f * side;
    const float density = std::clamp(options.guideDensity, 1.0f, RemeshOptions::kMaxGuideDensity);
    if (density > 1.0f) {
        const GuideField field(curves, input.constraints.guideReach);
        if (input.density.size() != tri.vertexCount()) {
            input.density.assign(tri.vertexCount(), 1.0f);
        }
        for (uint32_t v = 0; v < tri.vertexCount(); ++v) {
            const GuideField::Nearest closest = field.nearest(tri.positions[v]);
            if (closest.found) {
                const float w = guideWeight(closest.distance, 0.0f, input.constraints.guideReach);
                input.density[v] *= 1.0f + (density - 1.0f) * w;
            }
        }
        input.adaptive = true;
    }
    input.constraints.guides = std::move(curves);
}

// Untangling (fix request C-002): on a narrow, sharply curved part (the test head's nose)
// QuadriFlow can leave a knot of tiny quads folded over each other, faces meeting at more
// than 90 degrees along an edge, which a remesh that rounds sharp edges should never leave.
// With preserveSharpEdges a box's kept edges are 90 degrees, so there only faces nearly back
// to back, at more than 150, count as folded. Each round finds those edges, takes the
// vertices of their faces and a few rings around them, relaxes them by kUntanglePasses passes
// (each vertex to its edge neighbours' mean), then puts them back onto `surface` (the
// triangles QuadriFlow solved on), until no fold is left or kUntangleRounds have run.
// Snapping only after the passes matters: snapped every pass, a knot on a narrow ridge
// collapses into slivers instead of opening. A pleat (a strip of quads folded under its
// neighbours, as at 19 000 target quads on the test head) opens only a little each round,
// hence the many passes and rounds; the knots are small, so they cost little. Border vertices
// stay (with symmetry the cut, which must stay on the plane). Returns the vertices moved,
// counted once each, and the folded edges left.
//
// Knot by knot (2026-12-04 hand test: shards at the Head's eye corner and where the ear meets
// the head, with the untangling moving no vertex at all): each knot (its vertices joined
// through faces) is kept or put back on its own, by whether its region came out less tangled,
// so one knot that will not open no longer undoes the others; a knot that will not open is
// tried again with more rings around it (kUntangleRingSteps), a larger patch to relax. And a
// vertex goes back onto the surface on its own side: the nearest point on a triangle facing
// the way the surface faced where the vertex was before the untangling (SurfaceRegion), so a
// vertex in a crease (an eyelid's corner, the fold behind an ear) is not snapped across onto
// the crease's other wall, which folded the patch again. A knot is kept only if its region
// also comes out no rougher, within kUntangleRoughness: the excess of its edges sharper than
// kRoughCosine (60 degrees) summed. Under the Rabbit's belly, where the hind paw lies against
// it, a knot of one folded edge opened by making 11 such edges 17 (excess 3.96 to 4.97), and
// its levels had 61 folded edges instead of none; the Head's and the Hand's knots that open
// come out smoother, or at most 8 % rougher while a pleat opens over several rounds.
constexpr float kFoldedCosine = 0.0f;         // cos 90 degrees
constexpr float kFoldedCosineSharp = -0.866f; // cos 150 degrees
// A fold is the faces turning where the surface does not: the surface under the two faces
// must turn at least kFoldMarginDegrees less than the fold angle. Without the margin a box's
// 90-degree edges counted (their surface turns exactly the fold angle, the test's dot within
// rounding of 0), which the all-or-nothing untangling hid by putting everything back; knot by
// knot, it flattened most of a 600-quad box.
constexpr float kFoldMarginDegrees = 45.0f;
constexpr int kUntangleRounds = 20;
constexpr std::array<int, 3> kUntangleRingSteps = {2, 3, 5};
constexpr int kUntanglePasses = 32;
constexpr float kRoughCosine = 0.5f; // cos 60 degrees
constexpr double kUntangleRoughness = 1.1;

struct Untangled {
    uint64_t moved = 0;
    uint64_t folded = 0; // folded edges left where the surface does not fold as much
};

Untangled untangleFolds(Mesh& mesh, const Mesh& surface, float foldedCosine) {
    if (mesh.faceCount() == 0) {
        return {};
    }
    const Adjacency adjacency = buildAdjacency(mesh);
    const uint32_t vertexCount = mesh.vertexCount();
    std::vector<char> border(vertexCount, 0);
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        if (adjacency.facesAroundEdge(e).size() != 2) {
            border[adjacency.edges[e].v0] = border[adjacency.edges[e].v1] = 1;
        }
    }
    bake::SourceSurface target;
    std::string error;
    if (!bake::buildSourceSurface(surface, true, target, error)) {
        return {};
    }
    const auto triangleNormal = [&](const ClosestPoint& nearest) {
        const Vec3 a = surface.positions[nearest.triangle[0]];
        return normalize(
            cross(surface.positions[nearest.triangle[1]] - a, surface.positions[nearest.triangle[2]] - a));
    };
    std::vector<char> moved(vertexCount, 0);
    std::vector<Vec3> normals(mesh.faceCount());
    const auto faceNormal = [&](uint32_t f) { return normalize(polygonNormalTimesTwoArea(mesh, f)); };
    // The normal of `surface` nearest face f's centre: where it turns as sharply as the
    // faces do (a thin wall's rim, a tooth's edge), the faces follow the surface, not a knot.
    const auto sourceNormal = [&](uint32_t f) {
        Vec3 centre{};
        const std::span<const uint32_t> corners = mesh.faceVertices(f);
        for (const uint32_t v : corners) {
            centre += mesh.positions[v];
        }
        const ClosestPoint nearest =
            closestPoint(*target.bvh, surface, centre / static_cast<float>(corners.size()));
        return nearest.found ? triangleNormal(nearest) : faceNormal(f);
    };
    const float surfaceCosine = static_cast<float>(std::cos(std::acos(static_cast<double>(foldedCosine)) -
                                                            kFoldMarginDegrees * 3.14159265358979 / 180.0));
    const auto foldedEdge = [&](uint32_t e) {
        const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
        return faces.size() == 2 && dot(normals[faces[0]], normals[faces[1]]) < foldedCosine &&
               dot(sourceNormal(faces[0]), sourceNormal(faces[1])) >= surfaceCosine;
    };
    // Each vertex's side of the surface (above), found when it is first in a knot.
    std::vector<Vec3> side(vertexCount);
    std::vector<char> sided(vertexCount, 0);
    const auto refreshNormals = [&] {
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            normals[f] = faceNormal(f);
        }
    };

    for (const int rings : kUntangleRingSteps) {
        for (int round = 0; round < kUntangleRounds; ++round) {
            refreshNormals();
            std::vector<char> knot(vertexCount, 0);
            bool folded = false;
            for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
                if (foldedEdge(e)) {
                    folded = true;
                    for (const uint32_t f : adjacency.facesAroundEdge(e)) {
                        for (const uint32_t v : mesh.faceVertices(f)) {
                            knot[v] = 1;
                        }
                    }
                }
            }
            if (!folded) {
                break;
            }
            for (int ring = 0; ring < rings; ++ring) {
                std::vector<char> grown = knot;
                for (uint32_t v = 0; v < vertexCount; ++v) {
                    if (knot[v]) {
                        for (const uint32_t n : adjacency.verticesAroundVertex(v)) {
                            grown[n] = 1;
                        }
                    }
                }
                knot = std::move(grown);
            }
            // The knots: knot vertices joined through the faces they share. A face with a knot
            // corner belongs to that corner's knot (its knot corners are all of one knot).
            constexpr uint32_t kNone = ~0u;
            std::vector<uint32_t> component(vertexCount, kNone);
            uint32_t knots = 0;
            std::vector<uint32_t> stack;
            for (uint32_t seed = 0; seed < vertexCount; ++seed) {
                if (!knot[seed] || component[seed] != kNone) {
                    continue;
                }
                component[seed] = knots;
                stack.push_back(seed);
                while (!stack.empty()) {
                    const uint32_t v = stack.back();
                    stack.pop_back();
                    for (const uint32_t f : adjacency.facesAroundVertex(v)) {
                        for (const uint32_t u : mesh.faceVertices(f)) {
                            if (knot[u] && component[u] == kNone) {
                                component[u] = knots;
                                stack.push_back(u);
                            }
                        }
                    }
                }
                ++knots;
            }
            std::vector<uint32_t> faceKnot(mesh.faceCount(), kNone);
            for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
                for (const uint32_t v : mesh.faceVertices(f)) {
                    if (component[v] != kNone) {
                        faceKnot[f] = component[v];
                        break;
                    }
                }
            }
            // How tangled each knot's region is: its folded edges and its faces turned against
            // the surface. A knot is kept only if its region comes out less tangled: relaxed
            // and snapped, a small piece (a tooth of a few hundred quads, nearly all of it
            // inside the rings) or a thin wall can crumple instead of opening (the Skull
            // starter's teeth).
            const auto tangles = [&] {
                std::vector<uint64_t> count(knots, 0);
                for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
                    if (faceKnot[f] != kNone) {
                        normals[f] = faceNormal(f);
                    }
                }
                for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
                    if (faceKnot[f] != kNone && dot(normals[f], sourceNormal(f)) < 0.0f) {
                        ++count[faceKnot[f]];
                    }
                }
                for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
                    const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
                    uint32_t k = kNone;
                    for (const uint32_t f : faces) {
                        k = k == kNone ? faceKnot[f] : k;
                    }
                    if (k != kNone && foldedEdge(e)) {
                        ++count[k];
                    }
                }
                return count;
            };
            const std::vector<uint64_t> before = tangles();
            // How rough each knot's region is: the excess of its edges sharper than kRoughCosine.
            const auto roughness = [&] {
                std::vector<double> excess(knots, 0.0);
                for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
                    if (faceKnot[f] != kNone) {
                        normals[f] = faceNormal(f);
                    }
                }
                for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
                    const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
                    if (faces.size() != 2) {
                        continue;
                    }
                    const uint32_t k = faceKnot[faces[0]] != kNone ? faceKnot[faces[0]] : faceKnot[faces[1]];
                    const float d = dot(normals[faces[0]], normals[faces[1]]);
                    if (k != kNone && d < kRoughCosine) {
                        excess[k] += static_cast<double>(kRoughCosine - d);
                    }
                }
                return excess;
            };
            const std::vector<double> roughBefore = roughness();
            const std::vector<Vec3> kept = mesh.positions;
            for (uint32_t v = 0; v < vertexCount; ++v) {
                if (knot[v] && !sided[v]) {
                    const ClosestPoint nearest = closestPoint(*target.bvh, surface, mesh.positions[v]);
                    side[v] = nearest.found ? triangleNormal(nearest) : Vec3{};
                    sided[v] = 1;
                }
            }
            for (int pass = 0; pass < kUntanglePasses; ++pass) {
                std::vector<Vec3> next = mesh.positions;
                for (uint32_t v = 0; v < vertexCount; ++v) {
                    const std::span<const uint32_t> around = adjacency.verticesAroundVertex(v);
                    if (!knot[v] || border[v] || around.empty()) {
                        continue;
                    }
                    Vec3 mean{};
                    for (const uint32_t n : around) {
                        mean += mesh.positions[n];
                    }
                    next[v] = mean / static_cast<float>(around.size());
                }
                mesh.positions = std::move(next);
            }
            parallelFor(vertexCount, 1024, [&](std::size_t begin, std::size_t end) {
                for (std::size_t v = begin; v < end; ++v) {
                    if (!knot[v] || border[v]) {
                        continue;
                    }
                    const Vec3 p = mesh.positions[v];
                    ClosestPoint onSurface =
                        regionClosest(*target.bvh, surface, p,
                                      SurfaceRegion{p, std::numeric_limits<float>::max(), side[v]});
                    if (!onSurface.found) {
                        onSurface = closestPoint(*target.bvh, surface, p);
                    }
                    if (onSurface.found) {
                        mesh.positions[v] = onSurface.point;
                    }
                }
            });
            const std::vector<uint64_t> after = tangles();
            const std::vector<double> roughAfter = roughness();
            std::vector<char> better(knots, 0);
            uint32_t opened = 0;
            for (uint32_t k = 0; k < knots; ++k) {
                better[k] =
                    after[k] < before[k] && roughAfter[k] <= kUntangleRoughness * roughBefore[k] ? 1 : 0;
                opened += better[k];
            }
            for (uint32_t v = 0; v < vertexCount; ++v) {
                if (component[v] == kNone || border[v]) {
                    continue;
                }
                if (!better[component[v]]) {
                    mesh.positions[v] = kept[v]; // no better: the same knot would only do the same again
                } else {
                    moved[v] = 1;
                }
            }
            if (opened == 0) {
                break; // the next ring step, a larger patch
            }
        }
    }
    Untangled result;
    result.moved = static_cast<uint64_t>(std::count(moved.begin(), moved.end(), char{1}));
    refreshNormals();
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        result.folded += foldedEdge(e) ? 1 : 0;
    }
    return result;
}

// QuadriFlow runs on a piece with other seeds while it leaves folds (remeshPiece), when the
// piece is asked for at least kSeedRetryQuads and is not already being remeshed finer: a piece
// that comes out short (a tooth, or the Skull's cranium with guides) is remeshed finer instead
// (remesh.cpp), and seeds on top of that took the Skull with guides from 52 to 250 s.
constexpr uint32_t kSeedAttempts = 3;
constexpr uint32_t kSeedRetryQuads = 1000;
// The piece's vertices fittedDistance measures from, at most (every n-th beyond).
constexpr uint32_t kBackSamples = 1u << 18;

// The largest distance, both ways, between `base`'s limit surface and the piece `surface`
// (whose BVH is built): from each base vertex's limit position (cage_fit.h limitPositions) to
// the piece, and from the piece's vertices (at most kBackSamples of them) to the base's faces
// at their limit positions, a cage of the limit surface as fine as the base. The base level
// itself if OpenSubdiv refuses its topology, or with `polygonal` (no levels: the base is what
// is seen).
float fittedDistance(const Mesh& base, const bake::SourceSurface& surface, bool polygonal) {
    Mesh limit = base;
    if (std::vector<Vec3> limits = polygonal ? std::vector<Vec3>{} : limitPositions(base, base.positions);
        !limits.empty()) {
        limit.positions = std::move(limits);
    }
    std::vector<float> outward(limit.vertexCount(), 0.0f);
    parallelFor(limit.vertexCount(), 1024, [&](std::size_t begin, std::size_t end) {
        for (std::size_t v = begin; v < end; ++v) {
            const ClosestPoint nearest = closestPoint(*surface.bvh, *surface.mesh, limit.positions[v]);
            outward[v] = nearest.found ? nearest.distance : 0.0f;
        }
    });
    float farthest = outward.empty() ? 0.0f : *std::max_element(outward.begin(), outward.end());
    bake::SourceSurface limitSurface;
    std::string error;
    if (!bake::buildSourceSurface(limit, true, limitSurface, error)) {
        return farthest;
    }
    const std::vector<Vec3>& from = surface.mesh->positions;
    const std::size_t stride = std::max<std::size_t>(1, (from.size() + kBackSamples - 1) / kBackSamples);
    std::vector<float> back((from.size() + stride - 1) / stride, 0.0f);
    parallelFor(back.size(), 1024, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            const ClosestPoint nearest = closestPoint(*limitSurface.bvh, limit, from[i * stride]);
            back[i] = nearest.found ? nearest.distance : 0.0f;
        }
    });
    if (!back.empty()) {
        farthest = std::max(farthest, *std::max_element(back.begin(), back.end()));
    }
    return farthest;
}

// The edges of `mesh` whose faces turn more than `foldedCosine` (the untangling's fold
// angle) against each other. Unlike the untangling's count it does not leave out where the
// surface itself folds as much, which is the same for every attempt at a piece.
uint64_t foldedEdges(const Mesh& mesh, float foldedCosine) {
    const Adjacency adjacency = buildAdjacency(mesh);
    uint64_t folded = 0;
    for (uint32_t e = 0; e < adjacency.edges.size(); ++e) {
        const std::span<const uint32_t> faces = adjacency.facesAroundEdge(e);
        folded +=
            faces.size() == 2 && dot(normalize(polygonNormalTimesTwoArea(mesh, faces[0])),
                                     normalize(polygonNormalTimesTwoArea(mesh, faces[1]))) < foldedCosine
                ? 1
                : 0;
    }
    return folded;
}

// A base vertex within this many quad sides of a frozen-border feature edge is on the loop
// QuadriFlow made along it, which the cage fit holds.
constexpr float kHeldOnLoop = 0.1f;

// With preserve sharp edges, a base edge whose faces turn more than this is one QuadriFlow
// kept (its sharp-edge test, remesh_options.h), which the cage fit holds.
constexpr float kSharpDegrees = 60.0f;

// Per vertex of `base`, whether it lies within `reach` of one of `edges` (of `tri`): a grid of
// cells as wide as the longest edge or `reach`, each edge entered in the cells its box meets.
std::vector<uint8_t> onFeatureEdges(const Mesh& base, const Mesh& tri, std::span<const Edge> edges,
                                    float reach) {
    std::vector<uint8_t> on(base.vertexCount(), 0);
    if (edges.empty() || !(reach > 0.0f)) {
        return on;
    }
    float cell = reach;
    for (const Edge& e : edges) {
        cell = std::max(cell, length(tri.positions[e.v1] - tri.positions[e.v0]));
    }
    const auto cellOf = [cell](float x) { return static_cast<int64_t>(std::floor(x / cell)); };
    const auto key = [](int64_t x, int64_t y, int64_t z) {
        return (static_cast<uint64_t>(x & 0x1fffff) << 42) | (static_cast<uint64_t>(y & 0x1fffff) << 21) |
               static_cast<uint64_t>(z & 0x1fffff);
    };
    std::unordered_map<uint64_t, std::vector<uint32_t>> grid;
    for (uint32_t i = 0; i < edges.size(); ++i) {
        const Vec3 a = tri.positions[edges[i].v0];
        const Vec3 b = tri.positions[edges[i].v1];
        for (int64_t x = cellOf(std::min(a.x, b.x)); x <= cellOf(std::max(a.x, b.x)); ++x) {
            for (int64_t y = cellOf(std::min(a.y, b.y)); y <= cellOf(std::max(a.y, b.y)); ++y) {
                for (int64_t z = cellOf(std::min(a.z, b.z)); z <= cellOf(std::max(a.z, b.z)); ++z) {
                    grid[key(x, y, z)].push_back(i);
                }
            }
        }
    }
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        const Vec3 p = base.positions[v];
        for (int64_t dx = -1; dx <= 1 && !on[v]; ++dx) {
            for (int64_t dy = -1; dy <= 1 && !on[v]; ++dy) {
                for (int64_t dz = -1; dz <= 1 && !on[v]; ++dz) {
                    const auto it = grid.find(key(cellOf(p.x) + dx, cellOf(p.y) + dy, cellOf(p.z) + dz));
                    if (it == grid.end()) {
                        continue;
                    }
                    for (const uint32_t i : it->second) {
                        const Vec3 a = tri.positions[edges[i].v0];
                        const Vec3 ab = tri.positions[edges[i].v1] - a;
                        const float squared = dot(ab, ab);
                        const float t =
                            squared > 0.0f ? std::clamp(dot(p - a, ab) / squared, 0.0f, 1.0f) : 0.0f;
                        if (length(p - (a + ab * t)) <= reach) {
                            on[v] = 1;
                            break;
                        }
                    }
                }
            }
        }
    }
    return on;
}

} // namespace

// `mesh`'s polygons as fan triangles, with its positions and freeze mask.
Mesh triangulated(const Mesh& mesh) {
    Mesh tri;
    tri.positions = mesh.positions;
    tri.freeze = mesh.freeze;
    tri.faces.reserve(mesh.corners.size());
    tri.corners.reserve(3 * mesh.corners.size());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t k = 1; k + 1 < v.size(); ++k) {
            tri.addFace({v[0], v[k], v[k + 1]});
        }
    }
    return tri;
}

double surfaceArea(const Mesh& mesh) {
    double area = 0.0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        area += 0.5 * static_cast<double>(length(polygonNormalTimesTwoArea(mesh, f)));
    }
    return area;
}

// A control reporting into [from, to] of the caller's.
RemeshControl part(const RemeshControl& control, double from, double to) {
    RemeshControl sub;
    sub.cancel = control.cancel;
    if (control.progress) {
        sub.progress = [&control, from, to](double f) { control.report(from + (to - from) * f); };
    }
    return sub;
}

bool preferAttempt(const AttemptScore& candidate, const AttemptScore& kept) {
    if (candidate.countOk != kept.countOk) {
        return candidate.countOk; // the count set is the count wanted (2026-12-04)
    }
    // Shape first (the Head's out/back distance was what the retries were for), but a much
    // nearer attempt does not win by folding far more: then neither is clearly better.
    const bool candidateNearer = kAttemptRatio * candidate.distance < kept.distance;
    const bool keptNearer = kAttemptRatio * kept.distance < candidate.distance;
    if (candidateNearer || keptNearer) {
        const bool candidateFolds =
            static_cast<double>(candidate.folds) > kAttemptRatio * static_cast<double>(kept.folds);
        return candidateNearer && !candidateFolds;
    }
    if (candidate.folds != kept.folds) {
        return candidate.folds < kept.folds;
    }
    return candidate.distance < kept.distance;
}

void addPieceTimes(RemeshReport& into, const RemeshReport& attempt) {
    into.seedRetries += attempt.seedRetries; // runs made, like the times
    into.coarsenSeconds += attempt.coarsenSeconds;
    into.densitySeconds += attempt.densitySeconds;
    into.cageFitSeconds += attempt.cageFitSeconds;
}

void addPieceCounts(RemeshReport& into, const RemeshReport& attempt) {
    into.coarsenedTriangles += attempt.coarsenedTriangles;
    into.frozenBorderEdges += attempt.frozenBorderEdges;
    into.cleanup.degenerate += attempt.cleanup.degenerate;
    into.cleanup.duplicates += attempt.cleanup.duplicates;
    into.cleanup.nonManifold += attempt.cleanup.nonManifold;
    into.cleanup.unusedVertices += attempt.cleanup.unusedVertices;
    into.untangledVertices += attempt.untangledVertices;
    into.untangleFoldsLeft += attempt.untangleFoldsLeft;
    into.cageFitVertices += attempt.cageFitVertices;
    into.cageFitUndone += attempt.cageFitUndone;
}

PieceRemesh remeshPiece(const Mesh& piece, uint32_t targetFaces, const RemeshOptions& options,
                        const RemeshControl& control, bool seedRetries) {
    using Clock = std::chrono::steady_clock;
    PieceRemesh out;
    RemeshReport& report = out.report;
    // Pre-coarsening (ADR-024 amendment): QuadriFlow's time grows with the mesh it solves
    // on, which it never makes coarser than about 10 triangles per target quad (it splits
    // longer edges), so a 2 M-triangle scan to 20 k quads is first decimated to 10 per quad.
    // Any source denser than that is (amended 2026-12-03, rework R2): QuadriFlow's base is
    // better on the decimated copy than on the dense source itself, whose triangles are
    // uniform where the decimation's follow the curvature (the Head starter at 3 levels,
    // 422 k triangles to 20 k quads: the cage's largest distance 1.74 to 1.23 % of the
    // diagonal; the top level's source-to-new distance 1.49 to 0.82 %, the Skull's 2.33 to
    // 1.83 %, with the rework's reprojection and cage fit). Not on every starter: on the decimated Rabbit
    // QuadriFlow left a knot at a paw that the untangling did not open (folded edges 4 to 126; since
    // rework R4, adaptive density and the seed retries below). Borders
    // (the symmetry cut among them, which must stay on the plane) and the frozen region's
    // border stay; no detail is lost: reprojection samples `source.surface`.
    const uint64_t coarse = static_cast<uint64_t>(options.coarseTrianglesPerQuad) * targetFaces;
    const Mesh* tri = &piece;
    Mesh coarsened;
    Mesh cut;
    if (coarse > 0 && piece.faceCount() > coarse) {
        const auto coarsenStart = Clock::now();
        DecimateOptions decimation;
        decimation.targetTriangles = coarse;
        decimation.keepFreezeBorder = options.keepFrozenBoundary && !piece.freeze.empty();
        decimation.cancel = control.cancel;
        DecimateResult coarser = decimate(piece, decimation);
        if (coarser.cancelled || control.cancelled()) {
            out.cancelled = true;
            return out;
        }
        if (!coarser.ok) {
            out.error = coarser.error;
            return out;
        }
        coarsened = std::move(coarser.mesh);
        tri = &coarsened;
        report.coarsenedTriangles += tri->faceCount();
        report.coarsenSeconds += std::chrono::duration<double>(Clock::now() - coarsenStart).count();
    }

    QuadRemeshInput input;
    if (options.keepFrozenBoundary && !tri->freeze.empty()) {
        FrozenBorder border = frozenBorder(*tri, targetFaces);
        cut = std::move(border.mesh);
        tri = &cut;
        input.constraints = std::move(border.constraints);
        report.frozenBorderEdges += input.constraints.featureEdges.size();
    }
    if (control.cancelled()) {
        out.cancelled = true;
        return out;
    }
    if (options.adaptiveDensity) {
        const auto densityStart = Clock::now();
        input.density = adaptiveDensity(*tri, targetFaces);
        report.densitySeconds += std::chrono::duration<double>(Clock::now() - densityStart).count();
    }
    input.triangles = tri;
    input.targetFaces = targetFaces;
    input.wantedFaces = targetFaces;
    input.countDraws = kCountDraws;
    input.countTolerance = kDrawTolerance;
    input.adaptive = options.adaptiveDensity;
    input.preserveSharp = options.preserveSharpEdges;
    // Open borders keep their shape; with symmetry the cut is one of them and must stay on
    // the plane for the halves to weld.
    input.preserveBoundary = true;
    if (!options.guideCurves.empty()) {
        applyGuides(*tri, options, targetFaces, input);
    }
    // QuadriFlow can leave a knot the untangling does not open (on the decimated Rabbit, one at
    // a paw: all of its top level's folds). Where it does, the piece is solved again with the
    // next seeds, at most kSeedAttempts in all (on pieces asked for kSeedRetryQuads or more, not
    // already being remeshed finer), each attempt cleaned, untangled and cage-fitted, and kept by
    // preferAttempt: the fitted base's folded edges and the largest distance both ways between its
    // limit surface and the piece (fittedDistance). A piece that comes out with bridges (quads
    // across a thin wall, bridges.h) is solved again too, with the same seed and more
    // density around them while that takes them down, else with the next seed. The same
    // options and seed give the same mesh.
    const float foldedCosine = options.preserveSharpEdges ? kFoldedCosineSharp : kFoldedCosine;
    out.solvedArea = surfaceArea(*tri);
    const auto side = static_cast<float>(std::sqrt(out.solvedArea / static_cast<double>(targetFaces)));
    // The cage fit (cage_fit.h) against the piece's own full surface (not the coarsened one),
    // the frozen region's loop and open borders held, the symmetry cut kept on its plane. Its
    // BVH is built once, for every attempt's fit and distance, after the first QuadriFlow run so
    // that run's peak does not hold it (the 2 M bench's peak rose by 116 MiB with it held).
    CageFitOptions fitting;
    fitting.seam = options.symmetry;
    fitting.seamSnap = 0.25f * side;
    fitting.sharpDegrees = options.preserveSharpEdges ? kSharpDegrees : 0.0f;
    fitting.polygonal = options.levels && *options.levels == 0; // no levels: the base is what is seen
    bake::SourceSurface surface;
    bool indexed = false;

    // The face count (2026-12-04 hand test: the count set is the count wanted). Each QuadriFlow
    // run tries up to kCountDraws asks for the target itself (QuadRemeshInput::countDraws: its
    // integer solve's yield went from 78 to 98 % of the ask). An attempt still more than
    // kCountTolerance off the target is retried too, as one that left folds is, asking for what
    // its yield says gives the target, within kCountCorrection, with the same seed (a new seed
    // only for folds): its draws then start from another ask.
    const uint32_t attempts = seedRetries && targetFaces >= kSeedRetryQuads ? kSeedAttempts : 1;
    uint32_t asked = targetFaces;
    uint32_t seed = options.seed;
    bool kept = false;   // an attempt has succeeded
    std::string failure; // the last failed attempt's error
    AttemptScore best;
    CleanupStats keptCleanup;
    Untangled keptUntangled;
    CageFit keptFit;
    std::size_t keptBridges = 0;
    std::size_t raisedFrom = 0; // the bridges the density was last raised around, on this seed
    const std::vector<float> askedDensity = attempts > 1 ? input.density : std::vector<float>{};
    for (uint32_t attempt = 0; attempt < attempts; ++attempt) {
        input.seed = seed;
        input.targetFaces = asked;
        report.seedRetries += attempt > 0 ? 1 : 0;
        QuadRemeshOutput quads = quadRemesh(input, control);
        if (quads.cancelled || control.cancelled()) {
            out.cancelled = true;
            return out;
        }
        if (!quads.ok) {
            failure = quads.error; // the attempt kept so far stands; the next seed is tried
            ++seed;
            continue;
        }
        Mesh base = std::move(quads.mesh);
        const CleanupStats cleanup = cleanQuadMesh(base);
        const Untangled untangled = untangleFolds(base, *tri, foldedCosine);
        CageFit fit;
        const auto fitStart = Clock::now();
        if (!kept) { // the first attempt that succeeded
            std::string error;
            indexed = bake::buildSourceSurface(piece, true, surface, error);
        }
        if (indexed) {
            fitting.held = onFeatureEdges(base, *tri, input.constraints.featureEdges, kHeldOnLoop * side);
            fit = fitCage(base, surface, fitting);
        }
        report.cageFitSeconds += std::chrono::duration<double>(Clock::now() - fitStart).count();
        // Measured only when attempts are compared: seed 0 left folds and more may follow. The
        // folds are the fitted base's, not those the untangling left: on the Rabbit those were 2,
        // 2 and 1 for seeds 0 to 2, the fitted base's 1, 4 and 6, and its top level's 1, 47 and 75.
        AttemptScore score;
        const uint32_t made = base.faceCount();
        score.countOk = std::fabs(static_cast<double>(made) - static_cast<double>(targetFaces)) <=
                        kCountTolerance * static_cast<double>(targetFaces);
        const std::vector<Vec3> bridged =
            indexed && attempts > 1 ? bridgeCentres(base, surface) : std::vector<Vec3>{};
        if (indexed && attempts > 1 &&
            (attempt > 0 || untangled.folded > 0 || !score.countOk || !bridged.empty())) {
            score.folds = foldedEdges(base, foldedCosine);
            score.distance = fittedDistance(base, surface, fitting.polygonal);
        }
        if (!kept || preferAttempt(score, best)) {
            kept = true;
            out.base = std::move(base);
            best = score;
            keptCleanup = cleanup;
            keptUntangled = untangled;
            keptFit = fit;
            keptBridges = bridged.size();
        }
        // Retried while the attempt kept still has folds the untangling left, as R4 did, misses
        // the count, or has bridges.
        if (keptUntangled.folded == 0 && best.countOk && keptBridges == 0) {
            break;
        }
        const bool raising = !bridged.empty() && !input.density.empty() &&
                             (raisedFrom == 0 || static_cast<double>(bridged.size()) <=
                                                     kBridgeProgress * static_cast<double>(raisedFrom));
        if (raising) {
            raiseDensity(input.density, *tri, bridged, side); // the same seed, more density there
            raisedFrom = bridged.size();
        } else if (!bridged.empty()) {
            ++seed; // the raise stalled (or uniform): the next seed, from the density first asked for
            input.density = askedDensity;
            raisedFrom = 0;
        } else {
            seed += untangled.folded > 0 ? 1 : 0;
        }
        if (made > 0) {
            const double next = static_cast<double>(asked) * static_cast<double>(targetFaces) / made;
            asked = static_cast<uint32_t>(
                std::lround(std::clamp(next, static_cast<double>(targetFaces) / kCountCorrection,
                                       static_cast<double>(targetFaces) * kCountCorrection)));
        }
    }
    if (!kept) {
        out.error = failure;
        return out;
    }
    report.cleanup.degenerate += keptCleanup.degenerate;
    report.cleanup.duplicates += keptCleanup.duplicates;
    report.cleanup.nonManifold += keptCleanup.nonManifold;
    report.cleanup.unusedVertices += keptCleanup.unusedVertices;
    report.untangledVertices += keptUntangled.moved;
    report.untangleFoldsLeft += keptUntangled.folded;
    report.cageFitVertices += keptFit.moved;
    report.cageFitUndone += keptFit.undone;
    return out;
}

} // namespace cumadh::remesh
