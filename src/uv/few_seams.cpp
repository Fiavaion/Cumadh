#include "uv/few_seams.h"

#include "uv/flatten.h"
#include "uv/uv_metrics.h"
#include "uv/uv_seams.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <queue>
#include <utility>

namespace cumadh::uv {
namespace {

constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();

// ARAP steps per flattening while seams are chosen, and for the final layout.
constexpr int kSearchIterations = 20;
constexpr int kFinalIterations = 60;
// A chart is good enough, and gets no more cuts, at an L2 stretch of kGoodStretch; it is
// kept only up to kMaxStretch (else its faces fall back to the caller's charts). A new cut
// must lower LSCM's mean area error by kMinGain, starts at a point whose LSCM area is off by more than
// kStretchToCut (either way), and a chart gets at most kMaxAddedCuts (kMaxTries tried).
constexpr double kGoodStretch = 1.10;
constexpr double kMaxStretch = 1.50;
constexpr double kMinGain = 0.01;
constexpr double kStretchToCut = 1.6;
constexpr int kMaxAddedCuts = 12;
constexpr int kMaxTries = 24;
// A new cut starts at least this share of the chart's greatest distance from its border:
// LSCM squeezes the end of every cut a little, and a cut from there gains nothing.
constexpr double kMinReach = 0.08;
// The most a point's squeeze counts for in choosing where to cut (LSCM's collapsed regions
// read as numerically zero area; past this they tie, and distance decides).
constexpr double kErrorCap = 25.0;

struct UnionFind {
    std::vector<uint32_t> parent;
    explicit UnionFind(std::size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0u); }
    uint32_t find(uint32_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    }
    bool unite(uint32_t a, uint32_t b) {
        a = find(a);
        b = find(b);
        if (a == b) {
            return false;
        }
        parent[std::max(a, b)] = std::min(a, b); // the lower root wins: deterministic
        return true;
    }
};

enum class EdgeKind : uint8_t { Outside, Boundary, Interior };

uint32_t cornerOf(const Mesh& mesh, uint32_t face, uint32_t vertex) {
    const Face& f = mesh.faces[face];
    for (uint32_t c = 0; c < f.cornerCount; ++c) {
        if (mesh.corners[f.firstCorner + c] == vertex) {
            return f.firstCorner + c;
        }
    }
    return kNone;
}

struct Cutter {
    const Mesh& mesh;
    const Adjacency& adjacency;
    const FewSeamsInput& input;
    std::vector<uint8_t> inSet;                 // per face
    std::vector<EdgeKind> kind;                 // per edge
    std::vector<std::array<uint32_t, 2>> sides; // per interior edge: its two faces
    std::vector<uint8_t> forced;                // per edge
    std::vector<uint8_t> cut;                   // per edge (interior edges only)
    std::vector<std::vector<uint32_t>> vertexEdges;
    std::vector<double> weight; // per edge: length x cost multiplier

    Cutter(const Mesh& m, const Adjacency& a, const FewSeamsInput& i) : mesh(m), adjacency(a), input(i) {}

    uint32_t other(uint32_t e, uint32_t v) const {
        return adjacency.edges[e].v0 == v ? adjacency.edges[e].v1 : adjacency.edges[e].v0;
    }
    bool open(uint32_t e) const {
        return kind[e] == EdgeKind::Boundary || (kind[e] == EdgeKind::Interior && cut[e]);
    }

    std::string classify() {
        inSet.assign(mesh.faceCount(), 0);
        for (const uint32_t f : input.faces) {
            inSet[f] = 1;
        }
        const std::size_t edgeCount = adjacency.edges.size();
        kind.assign(edgeCount, EdgeKind::Outside);
        sides.assign(edgeCount, {kNone, kNone});
        forced.assign(edgeCount, 0);
        cut.assign(edgeCount, 0);
        weight.assign(edgeCount, 0.0);
        vertexEdges.assign(mesh.vertexCount(), {});
        for (uint32_t e = 0; e < edgeCount; ++e) {
            uint32_t count = 0;
            for (const uint32_t f : adjacency.facesAroundEdge(e)) {
                if (inSet[f]) {
                    if (count < 2) {
                        sides[e][count] = f;
                    }
                    ++count;
                }
            }
            if (count > 2) {
                return "the mesh has an edge shared by more than two faces";
            }
            if (count == 0) {
                continue;
            }
            kind[e] = count == 1 ? EdgeKind::Boundary : EdgeKind::Interior;
            const Edge& edge = adjacency.edges[e];
            vertexEdges[edge.v0].push_back(e);
            vertexEdges[edge.v1].push_back(e);
            const float multiplier = e < input.edgeCost.size() ? input.edgeCost[e] : 1.0f;
            weight[e] = static_cast<double>(length(mesh.positions[edge.v1] - mesh.positions[edge.v0])) *
                        std::max(static_cast<double>(multiplier), 1e-6);
            if (kind[e] == EdgeKind::Interior && input.forcedSeams.count(edgeKey(edge.v0, edge.v1)) != 0) {
                forced[e] = 1;
                cut[e] = 1;
            }
        }
        return {};
    }

    // Step 1: the cut graph (see few_seams.h).
    void cutGraph() {
        std::vector<uint32_t> order;
        for (uint32_t e = 0; e < kind.size(); ++e) {
            if (kind[e] == EdgeKind::Interior && !forced[e]) {
                order.push_back(e);
            }
        }
        // The costliest edges join the spanning tree first: they stay uncut.
        std::stable_sort(order.begin(), order.end(),
                         [&](uint32_t a, uint32_t b) { return weight[a] > weight[b]; });
        UnionFind faces(mesh.faceCount());
        for (const uint32_t e : order) {
            cut[e] = faces.unite(sides[e][0], sides[e][1]) ? 0 : 1;
        }
        // Dangling branches, not painted seams nor boundaries, are pruned back.
        std::vector<uint32_t> degree(mesh.vertexCount(), 0);
        for (uint32_t e = 0; e < kind.size(); ++e) {
            if (open(e)) {
                ++degree[adjacency.edges[e].v0];
                ++degree[adjacency.edges[e].v1];
            }
        }
        std::vector<uint32_t> queue;
        for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
            if (degree[v] == 1) {
                queue.push_back(v);
            }
        }
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const uint32_t v = queue[i];
            if (degree[v] != 1) {
                continue;
            }
            for (const uint32_t e : vertexEdges[v]) {
                if (!open(e)) {
                    continue;
                }
                if (kind[e] == EdgeKind::Interior && !forced[e]) {
                    cut[e] = 0;
                    --degree[v];
                    const uint32_t w = other(e, v);
                    if (--degree[w] == 1) {
                        queue.push_back(w);
                    }
                }
                break;
            }
        }
    }

    // Dijkstra over uncut interior edges of the faces in `region` (per face flag) from
    // `sources`; returns the previous edge of every vertex reached.
    std::vector<uint32_t> paths(const std::vector<uint32_t>& sources, bool useWeight,
                                std::vector<double>& distance,
                                const std::function<bool(uint32_t)>& usable) const {
        distance.assign(mesh.vertexCount(), std::numeric_limits<double>::infinity());
        std::vector<uint32_t> previous(mesh.vertexCount(), kNone);
        using Item = std::pair<double, uint32_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
        for (const uint32_t s : sources) {
            distance[s] = 0.0;
            queue.push({0.0, s});
        }
        while (!queue.empty()) {
            const auto [d, v] = queue.top();
            queue.pop();
            if (d > distance[v]) {
                continue;
            }
            for (const uint32_t e : vertexEdges[v]) {
                if (!usable(e)) {
                    continue;
                }
                const uint32_t w = other(e, v);
                const Edge& edge = adjacency.edges[e];
                const double step =
                    useWeight
                        ? weight[e]
                        : static_cast<double>(length(mesh.positions[edge.v1] - mesh.positions[edge.v0]));
                if (d + step < distance[w] ||
                    (d + step == distance[w] && previous[w] != kNone && e < previous[w])) {
                    distance[w] = d + step;
                    previous[w] = e;
                    queue.push({distance[w], w});
                }
            }
        }
        return previous;
    }

    // A closed piece with nothing cut is opened along the cheapest path between its two
    // farthest points; one cut with a single painted edge (a slit, which no disk has) along
    // the cheapest path from that edge to the point farthest from it.
    void openClosedPieces() {
        UnionFind pieces(mesh.faceCount());
        for (uint32_t e = 0; e < kind.size(); ++e) {
            if (kind[e] == EdgeKind::Interior) {
                pieces.unite(sides[e][0], sides[e][1]);
            }
        }
        std::vector<uint8_t> isOpen(mesh.faceCount(), 0);
        std::vector<uint32_t> cutCount(mesh.faceCount(), 0);
        std::vector<uint32_t> slit(mesh.faceCount(), kNone); // a cut edge of the piece
        for (uint32_t e = 0; e < kind.size(); ++e) {
            if (!open(e)) {
                continue;
            }
            const uint32_t root = pieces.find(sides[e][0]);
            if (kind[e] == EdgeKind::Boundary) {
                isOpen[root] = 1;
            } else if (++cutCount[root] >= 2) {
                isOpen[root] = 1;
            } else {
                slit[root] = e;
            }
        }
        std::vector<uint8_t> done(mesh.faceCount(), 0);
        for (const uint32_t f : input.faces) {
            const uint32_t root = pieces.find(f);
            if (isOpen[root] || done[root]) {
                continue;
            }
            done[root] = 1;
            const auto inPiece = [&](uint32_t e) {
                return kind[e] == EdgeKind::Interior && pieces.find(sides[e][0]) == root;
            };
            std::vector<double> distance;
            const auto farthest = [&](uint32_t from) {
                paths({from}, false, distance, inPiece);
                uint32_t best = from;
                for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
                    if (std::isfinite(distance[v]) && distance[v] > distance[best]) {
                        best = v;
                    }
                }
                return best;
            };
            const uint32_t a = slit[root] != kNone ? adjacency.edges[slit[root]].v0
                                                   : farthest(mesh.corners[mesh.faces[f].firstCorner]);
            const uint32_t b = farthest(a);
            const std::vector<uint32_t> previous = paths({a}, true, distance, inPiece);
            for (uint32_t v = b; previous[v] != kNone; v = other(previous[v], v)) {
                cut[previous[v]] = 1;
            }
        }
    }
};

// The charts (faces joined across uncut interior edges) and their corners' chart vertices.
struct Wedges {
    std::vector<uint32_t> faceChart;    // per base face
    std::vector<uint32_t> cornerVertex; // per base corner: chart vertex (numbered per chart)
    std::vector<uint32_t> chartVertices;
    std::vector<std::vector<uint32_t>> chartFaces;
};

Wedges wedges(const Cutter& cutter) {
    const Mesh& mesh = cutter.mesh;
    Wedges result;
    UnionFind faces(mesh.faceCount());
    UnionFind corners(mesh.corners.size());
    for (uint32_t e = 0; e < cutter.kind.size(); ++e) {
        if (cutter.kind[e] != EdgeKind::Interior || cutter.cut[e]) {
            continue;
        }
        const auto [f, g] = cutter.sides[e];
        faces.unite(f, g);
        for (const uint32_t v : {cutter.adjacency.edges[e].v0, cutter.adjacency.edges[e].v1}) {
            corners.unite(cornerOf(mesh, f, v), cornerOf(mesh, g, v));
        }
    }
    result.faceChart.assign(mesh.faceCount(), kNoChart);
    std::vector<uint32_t> rootChart(mesh.faceCount(), kNone);
    for (const uint32_t f : cutter.input.faces) {
        const uint32_t root = faces.find(f);
        if (rootChart[root] == kNone) {
            rootChart[root] = static_cast<uint32_t>(result.chartFaces.size());
            result.chartFaces.emplace_back();
            result.chartVertices.push_back(0);
        }
        result.faceChart[f] = rootChart[root];
        result.chartFaces[rootChart[root]].push_back(f);
    }
    result.cornerVertex.assign(mesh.corners.size(), kNone);
    std::vector<uint32_t> rootVertex(mesh.corners.size(), kNone);
    for (const uint32_t f : cutter.input.faces) {
        const Face& face = mesh.faces[f];
        const uint32_t chart = result.faceChart[f];
        for (uint32_t c = face.firstCorner; c < face.firstCorner + face.cornerCount; ++c) {
            const uint32_t root = corners.find(c);
            if (rootVertex[root] == kNone) {
                rootVertex[root] = result.chartVertices[chart]++;
            }
            result.cornerVertex[c] = rootVertex[root];
        }
    }
    return result;
}

struct ChartLayout {
    Flattened cones;                                       // LSCM alone (see few_seams.h)
    Flattened flat;                                        // the layout kept
    std::vector<uint32_t> triangleFace;                    // per flatten triangle: its face
    std::vector<std::array<uint32_t, 3>> triangleVertices; // per flatten triangle: base vertices
    double area = 0.0;                                     // surface area
};

// Whether layout `a` is better than `b`: valid, fewer flipped triangles, then less stretch.
bool better(const Flattened& a, const Flattened& b) {
    return a.ok() && (!b.ok() || a.flipped < b.flipped || (a.flipped == b.flipped && a.stretch < b.stretch));
}

// Chart `chart` flattened with `iterations` ARAP steps (none: LSCM alone). ARAP in whole
// steps converges
// quickly but may flip a triangle or, from a poor start, end worse than LSCM; steps that
// never flip one are slower and only tried when needed. The best of them is kept.
ChartLayout layoutChart(const Mesh& mesh, const Wedges& w, uint32_t chart, const std::vector<float>& density,
                        int iterations) {
    ChartLayout layout;
    FlattenInput input;
    input.vertexCount = w.chartVertices[chart];
    for (const uint32_t f : w.chartFaces[chart]) {
        const Face& face = mesh.faces[f];
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            const uint32_t c[3] = {face.firstCorner, face.firstCorner + i, face.firstCorner + i + 1};
            const uint32_t v[3] = {mesh.corners[c[0]], mesh.corners[c[1]], mesh.corners[c[2]]};
            const float scale =
                density.empty() ? 1.0f : (density[v[0]] + density[v[1]] + density[v[2]]) / 3.0f;
            for (const uint32_t k : c) {
                input.triangles.push_back(w.cornerVertex[k]);
            }
            input.targets.push_back(
                flatTriangle(mesh.positions[v[0]], mesh.positions[v[1]], mesh.positions[v[2]], scale));
            layout.triangleFace.push_back(f);
            layout.triangleVertices.push_back({v[0], v[1], v[2]});
            layout.area += 0.5 * length(cross(mesh.positions[v[1]] - mesh.positions[v[0]],
                                              mesh.positions[v[2]] - mesh.positions[v[0]]));
        }
    }
    layout.cones = flatten(input, 0);
    layout.flat = layout.cones;
    if (!layout.cones.ok() || iterations == 0) {
        return layout;
    }
    Flattened arap = flatten(input, iterations);
    if (arap.ok() && arap.flipped > 0) {
        Flattened safe = flatten(input, iterations, true);
        if (better(safe, arap)) {
            arap = std::move(safe);
        }
    }
    if (better(arap, layout.flat)) {
        layout.flat = std::move(arap);
    }
    return layout;
}

// UV triangles of a chart whose insides overlap (the chart folds over itself: its border
// crosses itself, say fingers lying on each other).
uint64_t overlaps(const Mesh& mesh, const Wedges& w, uint32_t chart, const Flattened& flat) {
    Vec2 low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec2 high{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    for (const Vec2 uv : flat.uvs) {
        low = Vec2{std::min(low.x, uv.x), std::min(low.y, uv.y)};
        high = Vec2{std::max(high.x, uv.x), std::max(high.y, uv.y)};
    }
    const float size = std::max({high.x - low.x, high.y - low.y, 1e-20f});
    // The chart alone, scaled into one tile, as a mesh uv_metrics can test.
    Mesh piece;
    piece.positions = mesh.positions;
    for (const uint32_t f : w.chartFaces[chart]) {
        piece.addFace(mesh.faceVertices(f));
        const Face& face = mesh.faces[f];
        for (uint32_t c = face.firstCorner; c < face.firstCorner + face.cornerCount; ++c) {
            piece.uvs.push_back((flat.uvs[w.cornerVertex[c]] - low) * (0.98f / size) + Vec2{0.01f, 0.01f});
        }
    }
    return findOverlaps(piece).overlappingPairs;
}

} // namespace

FewSeamsCharts fewSeamCharts(const Mesh& base, const Adjacency& adjacency, const FewSeamsInput& input,
                             const std::function<bool(double)>& progress) {
    FewSeamsCharts result;
    const auto cancelled = [&](double fraction) {
        if (progress && !progress(fraction)) {
            result = FewSeamsCharts{};
            result.cancelled = true;
            return true;
        }
        return false;
    };
    if (input.faces.empty()) {
        result.error = "there is nothing to unwrap";
        return result;
    }
    if (!input.vertexDensity.empty() && input.vertexDensity.size() != base.vertexCount()) {
        result.error = "the density does not match the mesh";
        return result;
    }
    Cutter cutter{base, adjacency, input};
    if (result.error = cutter.classify(); !result.ok()) {
        return result;
    }
    cutter.cutGraph();
    cutter.openClosedPieces();
    Wedges w = wedges(cutter);

    // Steps 2 and 3, chart by chart (a new cut runs from inside a chart to its border, so it
    // never splits one and the chart numbers hold).
    const auto chartCount = static_cast<uint32_t>(w.chartFaces.size());
    std::vector<ChartLayout> layouts(chartCount);
    // Progress: the search 0..0.8 and the final layouts 0.8..1, evenly per chart.
    const auto share = [chartCount](uint32_t chart, double part) {
        return (static_cast<double>(chart) + part) / static_cast<double>(std::max(chartCount, 1u));
    };
    for (uint32_t chart = 0; chart < chartCount; ++chart) {
        if (cancelled(0.8 * share(chart, 0.0))) {
            return result;
        }
        layouts[chart] = layoutChart(base, w, chart, input.vertexDensity, kSearchIterations);
        std::vector<uint8_t> refused(base.vertexCount(), 0); // points whose cut did not help
        for (int tries = 0, added = 0; added < kMaxAddedCuts && tries < kMaxTries; ++tries) {
            if (cancelled(0.8 * share(chart, static_cast<double>(tries) / kMaxTries))) {
                return result;
            }
            const ChartLayout& layout = layouts[chart];
            if (!layout.cones.ok() || (layout.flat.flipped == 0 && layout.flat.stretch <= kGoodStretch)) {
                break;
            }
            // How much LSCM squeezes each point (the log of the area it loses): a cone of
            // positive curvature (a limb's tip, an ear) is where it squeezes most.
            std::vector<double> error(base.vertexCount(), -std::numeric_limits<double>::infinity());
            for (std::size_t t = 0; t < layout.triangleFace.size(); ++t) {
                for (const uint32_t v : layout.triangleVertices[t]) {
                    error[v] = std::max(error[v], -static_cast<double>(layout.cones.areaLog[t]));
                }
            }
            std::vector<uint8_t> inChart(base.vertexCount(), 0);
            for (const uint32_t f : w.chartFaces[chart]) {
                for (const uint32_t v : base.faceVertices(f)) {
                    inChart[v] = 1;
                }
            }
            // The chart's border: its open edges (boundary or cut), whose ends a new cut may
            // run to.
            std::vector<uint8_t> border(base.vertexCount(), 0);
            for (uint32_t e = 0; e < cutter.kind.size(); ++e) {
                const auto [f, g] = cutter.sides[e];
                if (cutter.open(e) &&
                    ((f != kNone && w.faceChart[f] == chart) || (g != kNone && w.faceChart[g] == chart))) {
                    border[adjacency.edges[e].v0] = 1;
                    border[adjacency.edges[e].v1] = 1;
                }
            }
            std::vector<uint32_t> sources;
            for (uint32_t v = 0; v < base.vertexCount(); ++v) {
                if (border[v]) {
                    sources.push_back(v);
                }
            }
            const auto usable = [&](uint32_t e) {
                return cutter.kind[e] == EdgeKind::Interior && !cutter.cut[e] &&
                       w.faceChart[cutter.sides[e][0]] == chart;
            };
            std::vector<double> reach; // surface distance from the border
            cutter.paths(sources, false, reach, usable);
            std::vector<double> distance; // cost from the border
            const std::vector<uint32_t> previous = cutter.paths(sources, true, distance, usable);
            // The point to relieve: the most squeezed past kStretchToCut, over its seams'
            // cost; among points squeezed alike (a region LSCM collapsed altogether), the one
            // farthest from the border, the region's tip.
            double farthest = 0.0;
            for (uint32_t v = 0; v < base.vertexCount(); ++v) {
                if (inChart[v] && std::isfinite(reach[v])) {
                    farthest = std::max(farthest, reach[v]);
                }
            }
            uint32_t worst = kNone;
            double worstScore = 0.0;
            for (uint32_t v = 0; v < base.vertexCount(); ++v) {
                if (!inChart[v] || border[v] || refused[v] || error[v] < std::log(kStretchToCut) ||
                    !std::isfinite(reach[v]) || reach[v] < kMinReach * farthest || previous[v] == kNone) {
                    continue;
                }
                double multiplier = 0.0;
                for (const uint32_t e : cutter.vertexEdges[v]) {
                    multiplier += e < input.edgeCost.size() ? input.edgeCost[e] : 1.0;
                }
                multiplier /= static_cast<double>(std::max<std::size_t>(cutter.vertexEdges[v].size(), 1));
                const double score =
                    (std::min(error[v], kErrorCap) + 0.01 * reach[v] / std::max(farthest, 1e-30)) /
                    std::max(multiplier, 1e-6);
                if (score > worstScore) {
                    worstScore = score;
                    worst = v;
                }
            }
            if (worst == kNone) {
                break;
            }
            std::vector<uint32_t> path;
            for (uint32_t v = worst; previous[v] != kNone; v = cutter.other(previous[v], v)) {
                path.push_back(previous[v]);
            }
            for (const uint32_t e : path) {
                cutter.cut[e] = 1;
            }
            Wedges tried = wedges(cutter);
            ChartLayout next = layoutChart(base, tried, chart, input.vertexDensity, 0);
            // A cut at a cone lowers LSCM's area error (smooth, where ARAP's stretch jumps
            // about while triangles are collapsed).
            const bool gained =
                next.cones.ok() && next.cones.meanAreaLog < (1.0 - kMinGain) * layout.cones.meanAreaLog;
            if (!gained) {
                for (const uint32_t e : path) {
                    cutter.cut[e] = 0;
                    refused[adjacency.edges[e].v0] = 1; // and every point it ran through
                    refused[adjacency.edges[e].v1] = 1;
                }
                continue;
            }
            w = std::move(tried);
            layouts[chart] = layoutChart(base, w, chart, input.vertexDensity, kSearchIterations);
            ++result.addedCuts;
            ++added;
        }
    }

    // The final layouts. A chart that is still not good (flipped or overlapping triangles,
    // or stretched past kMaxStretch) is left out, its faces for the caller's fallback.
    std::vector<uint8_t> kept(chartCount, 0);
    for (uint32_t chart = 0; chart < chartCount; ++chart) {
        if (cancelled(0.8 + 0.2 * share(chart, 0.0))) {
            return result;
        }
        layouts[chart] = layoutChart(base, w, chart, input.vertexDensity, kFinalIterations);
        const Flattened& flat = layouts[chart].flat;
        kept[chart] = flat.ok() && flat.flipped == 0 && flat.stretch <= kMaxStretch &&
                      overlaps(base, w, chart, flat) == 0;
    }

    result.cornerVertex.assign(base.corners.size(), kNoChart);
    result.faceChart.assign(base.faceCount(), kNoChart);
    double weighted = 0.0;
    double area = 0.0;
    for (uint32_t chart = 0; chart < chartCount; ++chart) {
        if (!kept[chart]) {
            result.leftOut.insert(result.leftOut.end(), w.chartFaces[chart].begin(),
                                  w.chartFaces[chart].end());
            continue;
        }
        const uint32_t id = result.charts++;
        const auto first = static_cast<uint32_t>(result.vertexUvs.size());
        result.vertexUvs.insert(result.vertexUvs.end(), layouts[chart].flat.uvs.begin(),
                                layouts[chart].flat.uvs.end());
        result.vertexChart.resize(result.vertexUvs.size(), id);
        for (const uint32_t f : w.chartFaces[chart]) {
            result.faceChart[f] = id;
            const Face& face = base.faces[f];
            for (uint32_t c = face.firstCorner; c < face.firstCorner + face.cornerCount; ++c) {
                result.cornerVertex[c] = first + w.cornerVertex[c];
            }
        }
        weighted += layouts[chart].flat.stretch * layouts[chart].area;
        area += layouts[chart].area;
    }
    std::sort(result.leftOut.begin(), result.leftOut.end());
    result.stretch = area > 0.0 ? weighted / area : 0.0;
    for (uint32_t e = 0; e < cutter.kind.size(); ++e) {
        result.cutEdges += cutter.kind[e] == EdgeKind::Interior && cutter.cut[e] ? 1 : 0;
    }
    return result;
}

} // namespace cumadh::uv
