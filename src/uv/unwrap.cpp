#include "uv/unwrap.h"

#include "core/image/udim.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/normals.h"
#include "core/multires/subdivision.h"
#include "uv/few_seams.h"
#include "uv/uv_pack.h"
#include "uv/uv_seams.h"
#include "uv/uv_symmetry.h"
#include "uv/xatlas_support.h"

#include <xatlas.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>

namespace cumadh::uv {
namespace {

constexpr uint32_t kNone = 0xffffffffu;

// Where corner `c` of an n-gon sits in its fan (triangles (0, i + 1, i + 2)): the first
// triangle using it and its position there.
std::pair<uint32_t, uint32_t> fanSlot(uint32_t c, uint32_t n) {
    if (c == 0) {
        return {0, 0};
    }
    if (c <= n - 2) {
        return {c - 1, 1};
    }
    return {n - 3, 2};
}

double signedArea2(Vec2 a, Vec2 b, Vec2 c) {
    return static_cast<double>(b.x - a.x) * (c.y - a.y) - static_cast<double>(c.x - a.x) * (b.y - a.y);
}

// A polygon's corners projected onto its own plane (Newell normal, any tangent), at
// `texelsPerUnit`, winding as the polygon does: the chart of its own a polygon gets when
// xatlas split it between charts (UnwrapResult::repairedFaces).
std::vector<Vec2> projectPolygon(const Mesh& mesh, uint32_t f, float texelsPerUnit) {
    const std::span<const uint32_t> v = mesh.faceVertices(f);
    Vec3 normal;
    for (std::size_t i = 0; i < v.size(); ++i) {
        const Vec3 a = mesh.positions[v[i]];
        const Vec3 b = mesh.positions[v[(i + 1) % v.size()]];
        normal += Vec3{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
    }
    normal = normalize(normal);
    const Vec3 helper = std::abs(normal.x) < 0.9f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const Vec3 tangent = normalize(cross(helper, normal));
    const Vec3 bitangent = cross(normal, tangent); // (tangent, bitangent, normal) right-handed
    std::vector<Vec2> uvs;
    for (const uint32_t vertex : v) {
        const Vec3 p = mesh.positions[vertex] - mesh.positions[v[0]];
        uvs.push_back(Vec2{dot(p, tangent), dot(p, bitangent)} * texelsPerUnit);
    }
    return uvs;
}

std::string checkInput(const Mesh& base, const UnwrapOptions& options) {
    if (base.faces.empty()) {
        return "the mesh has no faces";
    }
    if (!cornersInRange(base)) {
        return "the mesh's faces name corners or vertices it does not have";
    }
    for (const Face& face : base.faces) {
        if (face.cornerCount < 3) {
            return "the mesh has a face with fewer than three corners";
        }
    }
    if (options.resolution < 64 || options.resolution > 16384 || options.margin < 0 || options.margin > 64 ||
        options.tiles < 1 || options.tiles > 100 || !(options.controlStrength >= 0.0f) ||
        options.controlStrength > 4.0f || !(options.densityStrength >= 1.0f) ||
        options.densityStrength > 4.0f ||
        (options.symmetryAxis && (*options.symmetryAxis < 0 || *options.symmetryAxis > 2))) {
        return "the Auto UV settings are out of range";
    }
    return {};
}

// The fan triangles of the faces to unwrap, with their polygon ids and edge costs.
struct ChartInput {
    std::vector<uint32_t> faces;         // the faces unwrapped, ascending
    std::vector<uint32_t> firstTriangle; // per entry of `faces`
    std::vector<uint32_t> triangles;     // three vertices each
    std::vector<uint32_t> polygons;      // per triangle: its face
    std::vector<float> edgeCosts;        // per triangle edge
};

ChartInput chartInput(const Mesh& base, const MirrorHalves* halves, const std::unordered_set<uint64_t>& seams,
                      const std::vector<float>& weight, float strength) {
    ChartInput input;
    const auto cost = [&](uint32_t a, uint32_t b, bool polygonEdge) {
        if (!polygonEdge) {
            return 0.0f; // a fan diagonal: inside the polygon, which stays whole
        }
        if (seams.count(edgeKey(a, b)) != 0) {
            return xatlas::kForcedSeamCost;
        }
        return weight.empty() ? 0.0f : kControlCost * strength * 0.5f * (weight[a] + weight[b]);
    };
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        if (halves != nullptr && halves->source[f] != MirrorHalves::kUnwrapped) {
            continue;
        }
        input.faces.push_back(f);
        input.firstTriangle.push_back(static_cast<uint32_t>(input.polygons.size()));
        const std::span<const uint32_t> c = base.faceVertices(f);
        const auto n = static_cast<uint32_t>(c.size());
        for (uint32_t i = 0; i + 2 < n; ++i) {
            const uint32_t t[3] = {c[0], c[i + 1], c[i + 2]};
            input.triangles.insert(input.triangles.end(), t, t + 3);
            input.polygons.push_back(f);
            input.edgeCosts.push_back(cost(t[0], t[1], i == 0));
            input.edgeCosts.push_back(cost(t[1], t[2], true));
            input.edgeCosts.push_back(cost(t[2], t[0], i + 3 == n));
        }
    }
    return input;
}

// The protect / attract weight per vertex (attract - protect, both halves' paint when
// mirrored), or empty when neither is painted.
std::vector<float> controlWeights(const UvControls& controls, std::size_t vertexCount,
                                  const MirrorHalves* halves) {
    const bool protect = maskApplies(controls.protect, vertexCount);
    const bool attract = maskApplies(controls.attract, vertexCount);
    std::vector<float> weight;
    if (!protect && !attract) {
        return weight;
    }
    weight.assign(vertexCount, 0.0f);
    for (std::size_t v = 0; v < vertexCount; ++v) {
        float a = attract ? controls.attract[v] : 0.0f;
        float p = protect ? controls.protect[v] : 0.0f;
        if (halves != nullptr && v < halves->vertexMirror.size() && halves->vertexMirror[v] != kNone) {
            const uint32_t m = halves->vertexMirror[v];
            a = std::max(a, attract ? controls.attract[m] : 0.0f);
            p = std::max(p, protect ? controls.protect[m] : 0.0f);
        }
        weight[v] = a - p;
    }
    return weight;
}

// The painted density's texel density factor per vertex, `strength` to the power of the
// paint (the larger of a vertex's and its mirror's when mirrored), or empty when none is
// painted.
std::vector<float> densityFactors(const UvControls& controls, std::size_t vertexCount, float strength,
                                  const MirrorHalves* halves) {
    std::vector<float> factor;
    if (!maskApplies(controls.density, vertexCount) || strength == 1.0f) {
        return factor;
    }
    factor.assign(vertexCount, 1.0f);
    for (std::size_t v = 0; v < vertexCount; ++v) {
        float paint = std::clamp(controls.density[v], 0.0f, 1.0f);
        if (halves != nullptr && v < halves->vertexMirror.size() && halves->vertexMirror[v] != kNone) {
            paint = std::max(paint, std::clamp(controls.density[halves->vertexMirror[v]], 0.0f, 1.0f));
        }
        factor[v] = std::pow(strength, paint);
    }
    return factor;
}

// Pass 1's result read back per corner: each unwrapped corner's chart vertex.
struct Charted {
    std::vector<Vec2> vertexUvs;        // per chart vertex
    std::vector<uint32_t> vertexChart;  // per chart vertex (kNone: none)
    std::vector<uint32_t> cornerVertex; // per base corner (kNone: not unwrapped here)
    std::vector<uint32_t> faceChart;    // per base face (kNone: degenerate or mirrored)
    uint32_t repaired = 0;
};

// `chartCount` and `texelsPerUnit`: pass 1's charts and density, for the polygons it split.
Charted readCharts(const Mesh& base, const ChartInput& input, const xatlas::Mesh& out, uint32_t chartCount,
                   float texelsPerUnit) {
    Charted charted;
    charted.vertexUvs.resize(out.vertexCount);
    charted.vertexChart.resize(out.vertexCount);
    for (uint32_t v = 0; v < out.vertexCount; ++v) {
        charted.vertexUvs[v] = Vec2{out.vertexArray[v].uv[0], out.vertexArray[v].uv[1]};
        charted.vertexChart[v] =
            out.vertexArray[v].chartIndex < 0 ? kNone : static_cast<uint32_t>(out.vertexArray[v].chartIndex);
    }
    charted.cornerVertex.assign(base.corners.size(), kNone);
    charted.faceChart.assign(base.faceCount(), kNone);
    const auto chartOf = [&](uint32_t t) { return charted.vertexChart[out.indexArray[3 * t]]; };
    std::vector<uint32_t> degenerate;
    uint32_t nextChart = chartCount;
    for (std::size_t i = 0; i < input.faces.size(); ++i) {
        const uint32_t f = input.faces[i];
        const Face& face = base.faces[f];
        const uint32_t n = face.cornerCount;
        const uint32_t first = input.firstTriangle[i];
        const uint32_t chart = chartOf(first);
        bool split = false;
        bool anyCharted = chart != kNone;
        for (uint32_t t = first + 1; t < first + n - 2; ++t) {
            split = split || chartOf(t) != chart;
            anyCharted = anyCharted || chartOf(t) != kNone;
        }
        if (!anyCharted) {
            degenerate.push_back(f);
            continue;
        }
        if (split) {
            // xatlas's fallback for a chart it could not flatten re-grows it triangle by
            // triangle, which can cut a polygon in two (FORK.md). Such a polygon gets a
            // chart of its own, flat in its plane at pass 1's density.
            const std::vector<Vec2> island = projectPolygon(base, f, texelsPerUnit);
            charted.faceChart[f] = nextChart;
            for (uint32_t c = 0; c < n; ++c) {
                charted.cornerVertex[face.firstCorner + c] = static_cast<uint32_t>(charted.vertexUvs.size());
                charted.vertexUvs.push_back(island[c]);
                charted.vertexChart.push_back(nextChart);
            }
            ++nextChart;
            ++charted.repaired;
            continue;
        }
        charted.faceChart[f] = chart;
        for (uint32_t c = 0; c < n; ++c) {
            const auto [triangle, slot] = fanSlot(c, n);
            charted.cornerVertex[face.firstCorner + c] = out.indexArray[3 * (first + triangle) + slot];
        }
    }
    // Polygons xatlas could not chart at all (zero area): every corner on one point of a
    // neighbour's chart, so they take no UV area.
    std::vector<uint32_t> anyVertex(base.vertexCount(), kNone);
    for (const uint32_t f : input.faces) {
        const Face& face = base.faces[f];
        for (uint32_t c = 0; c < face.cornerCount; ++c) {
            const uint32_t v = base.corners[face.firstCorner + c];
            if (anyVertex[v] == kNone && charted.cornerVertex[face.firstCorner + c] != kNone) {
                anyVertex[v] = charted.cornerVertex[face.firstCorner + c];
            }
        }
    }
    for (const uint32_t f : degenerate) {
        const Face& face = base.faces[f];
        uint32_t point = kNone;
        for (uint32_t c = 0; c < face.cornerCount && point == kNone; ++c) {
            point = anyVertex[base.corners[face.firstCorner + c]];
        }
        if (point == kNone) {
            point = static_cast<uint32_t>(charted.vertexUvs.size());
            charted.vertexUvs.push_back(Vec2{});
            charted.vertexChart.push_back(kNone);
        }
        for (uint32_t c = 0; c < face.cornerCount; ++c) {
            charted.cornerVertex[face.firstCorner + c] = point;
        }
    }
    return charted;
}

// Turns every chart whose UV triangles wind clockwise over (u -> -u), so no texture shows
// mirrored; then, for symmetry, doubles u (see unwrap.h).
void orientCharts(const Mesh& base, const ChartInput& input, Charted& charted, bool doubleWidth) {
    std::vector<double> area;
    for (const uint32_t f : input.faces) {
        const uint32_t chart = charted.faceChart[f];
        if (chart == kNone) {
            continue;
        }
        if (chart >= area.size()) {
            area.resize(chart + 1, 0.0);
        }
        const Face& face = base.faces[f];
        const Vec2 a = charted.vertexUvs[charted.cornerVertex[face.firstCorner]];
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            area[chart] += signedArea2(a, charted.vertexUvs[charted.cornerVertex[face.firstCorner + i]],
                                       charted.vertexUvs[charted.cornerVertex[face.firstCorner + i + 1]]);
        }
    }
    for (std::size_t v = 0; v < charted.vertexUvs.size(); ++v) {
        const uint32_t chart = charted.vertexChart[v];
        if (chart != kNone && chart < area.size() && area[chart] < 0.0) {
            charted.vertexUvs[v].x = -charted.vertexUvs[v].x;
        }
        if (doubleWidth) {
            charted.vertexUvs[v].x *= 2.0f;
        }
    }
}

// The area of face `f` in 3D, over its fan triangles.
double faceArea(const Mesh& base, uint32_t f) {
    const std::span<const uint32_t> c = base.faceVertices(f);
    double area = 0.0;
    for (std::size_t i = 1; i + 1 < c.size(); ++i) {
        const Vec3 p0 = base.positions[c[0]];
        area += 0.5 * length(cross(base.positions[c[i]] - p0, base.positions[c[i + 1]] - p0));
    }
    return area;
}

// The mean of `factor` over face `f`'s vertices (1 when `factor` is empty).
double meanFactor(const Mesh& base, uint32_t f, const std::vector<float>& factor) {
    if (factor.empty()) {
        return 1.0;
    }
    const std::span<const uint32_t> c = base.faceVertices(f);
    double sum = 0.0;
    for (const uint32_t v : c) {
        sum += factor[v];
    }
    return sum / static_cast<double>(c.size());
}

// Scales each of xatlas's charts by its faces' area-weighted density factor, so a painted
// chart gets more texels (few seams scales per triangle instead, few_seams.h). `faces`: the
// faces charted.
void scaleByDensity(const Mesh& base, const std::vector<uint32_t>& faces, Charted& charted,
                    const std::vector<float>& factor) {
    if (factor.empty()) {
        return;
    }
    std::vector<double> weighted;
    std::vector<double> area;
    for (const uint32_t f : faces) {
        const uint32_t chart = charted.faceChart[f];
        if (chart == kNone) {
            continue;
        }
        if (chart >= area.size()) {
            area.resize(chart + 1, 0.0);
            weighted.resize(chart + 1, 0.0);
        }
        const double surface = faceArea(base, f);
        area[chart] += surface;
        weighted[chart] += surface * meanFactor(base, f, factor);
    }
    for (std::size_t v = 0; v < charted.vertexUvs.size(); ++v) {
        const uint32_t chart = charted.vertexChart[v];
        if (chart != kNone && chart < area.size() && area[chart] > 0.0) {
            charted.vertexUvs[v] = charted.vertexUvs[v] * static_cast<float>(weighted[chart] / area[chart]);
        }
    }
}

// Few seams' cost multiplier per adjacency edge: painted attract halves it per unit of
// strength-weighted paint (protect doubles it), and with `seamsOffFront` an edge facing +Z
// costs up to 1 + kFrontCost times as much.
constexpr float kFrontCost = 8.0f;

std::vector<float> seamCosts(const Mesh& base, const Adjacency& adjacency, const std::vector<float>& weight,
                             const UnwrapOptions& options) {
    std::vector<float> costs(adjacency.edges.size(), 1.0f);
    const std::vector<Vec3> normals =
        options.seamsOffFront ? computeVertexNormals(base) : std::vector<Vec3>{};
    for (std::size_t e = 0; e < adjacency.edges.size(); ++e) {
        const Edge& edge = adjacency.edges[e];
        float cost = 1.0f;
        if (!weight.empty()) {
            cost *= std::exp2(-kControlCost * options.controlStrength * 0.5f *
                              (weight[edge.v0] + weight[edge.v1]));
        }
        if (!normals.empty()) {
            const float facing = 0.5f * (normals[edge.v0].z + normals[edge.v1].z);
            cost *= 1.0f + kFrontCost * std::max(facing, 0.0f);
        }
        costs[e] = cost;
    }
    return costs;
}

// The faces of `input` that `keep` marks, with their triangles.
ChartInput subset(const ChartInput& input, const std::vector<uint8_t>& keep) {
    ChartInput out;
    for (std::size_t i = 0; i < input.faces.size(); ++i) {
        if (!keep[input.faces[i]]) {
            continue;
        }
        const uint32_t first = input.firstTriangle[i];
        const uint32_t end = i + 1 < input.faces.size() ? input.firstTriangle[i + 1]
                                                        : static_cast<uint32_t>(input.polygons.size());
        out.faces.push_back(input.faces[i]);
        out.firstTriangle.push_back(static_cast<uint32_t>(out.polygons.size()));
        for (uint32_t t = first; t < end; ++t) {
            out.triangles.insert(out.triangles.end(), input.triangles.begin() + 3 * t,
                                 input.triangles.begin() + 3 * t + 3);
            out.polygons.push_back(input.polygons[t]);
            out.edgeCosts.insert(out.edgeCosts.end(), input.edgeCosts.begin() + 3 * t,
                                 input.edgeCosts.begin() + 3 * t + 3);
        }
    }
    return out;
}

// Pass 1, charts: xatlas's default chart options (Cumadh's fork adds polygons and costs).
// Nothing on success; an empty string when cancelled; else the error.
std::optional<std::string> xatlasCharts(const Mesh& base, const ChartInput& input,
                                        const std::function<bool(double)>& progress, Charted& charted,
                                        float& texelsPerUnit) {
    AtlasHandle atlas;
    ProgressRange range(progress);
    xatlas::SetProgressCallback(atlas.get(), &ProgressRange::callback, &range);
    xatlas::MeshDecl decl;
    decl.vertexPositionData = base.positions.data();
    decl.vertexPositionStride = sizeof(Vec3);
    decl.vertexCount = base.vertexCount();
    decl.indexData = input.triangles.data();
    decl.indexCount = static_cast<uint32_t>(input.triangles.size());
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    decl.facePolygonData = input.polygons.data();
    decl.edgeCostData = input.edgeCosts.data();
    range.set(0.0, 0.05);
    if (const xatlas::AddMeshError added = xatlas::AddMesh(atlas.get(), decl);
        added != xatlas::AddMeshError::Success) {
        return std::string("xatlas refused the mesh: ") + xatlas::StringForEnum(added);
    }
    range.set(0.05, 0.5);
    xatlas::ComputeCharts(atlas.get(), xatlas::ChartOptions{});
    if (!range.cancelled()) {
        range.set(0.55, 0.05);
        xatlas::PackCharts(atlas.get(), xatlas::PackOptions{});
    }
    if (range.cancelled()) {
        return std::string();
    }
    const xatlas::Atlas& charts = *atlas.get();
    if (charts.meshCount != 1 || charts.meshes[0].indexCount != input.triangles.size()) {
        return std::string("xatlas returned unexpected charts");
    }
    charted = readCharts(base, input, charts.meshes[0], charts.chartCount, charts.texelsPerUnit);
    texelsPerUnit = charts.texelsPerUnit;
    return std::nullopt;
}

} // namespace

UnwrapResult unwrap(const Mesh& base, const UvControls& controls, const UnwrapOptions& options,
                    const std::function<bool(double)>& progress) {
    const auto started = std::chrono::steady_clock::now();
    UnwrapResult result;
    if (result.error = checkInput(base, options); !result.error.empty()) {
        return result;
    }
    const Adjacency adjacency = buildAdjacency(base);
    const bool symmetric = options.symmetryAxis.has_value();
    MirrorHalves halves;
    if (symmetric) {
        halves = splitHalves(base, adjacency, *options.symmetryAxis);
        if (!halves.ok()) {
            static const char* const kAxes[] = {"X", "Y", "Z"};
            result.error = std::string("no mirror symmetry was found across the ") +
                           kAxes[*options.symmetryAxis] + " centre plane (" + halves.error + ")";
            return result;
        }
    }
    const MirrorHalves* mirror = symmetric ? &halves : nullptr;
    const std::vector<float> weight = controlWeights(controls, base.vertexCount(), mirror);
    const std::vector<float> density =
        densityFactors(controls, base.vertexCount(), options.densityStrength, mirror);
    std::unordered_set<uint64_t> seams;
    if (maskApplies(controls.seams, base.vertexCount())) {
        for (const Edge& edge : seamPaths(base, adjacency, controls.seams)) {
            seams.insert(edgeKey(edge.v0, edge.v1));
            if (symmetric && halves.vertexMirror[edge.v0] != kNone && halves.vertexMirror[edge.v1] != kNone) {
                seams.insert(edgeKey(halves.vertexMirror[edge.v0], halves.vertexMirror[edge.v1]));
            }
        }
    }
    result.seamEdges = static_cast<uint32_t>(seams.size());
    const ChartInput input = chartInput(base, mirror, seams, weight, options.controlStrength);
    if (input.triangles.empty()) {
        result.error = "there is nothing to unwrap";
        return result;
    }

    // Pass 1, few seams: one chart per piece (few_seams.h). A mesh it cannot chart (an edge
    // on three faces) falls back to xatlas's charts.
    Charted charted;
    float passOneTexelsPerUnit = 1.0f; // few seams' charts are in surface units
    result.method = options.method;
    // `progress` with [0, span] mapped onto [from, to] (xatlasCharts reports 0 to 0.6).
    const auto mapped = [&progress](double from, double to, double span) -> std::function<bool(double)> {
        if (!progress) {
            return nullptr;
        }
        return [&progress, from, to, span](double f) { return progress(from + (to - from) * f / span); };
    };
    if (options.method == UnwrapMethod::FewSeams) {
        FewSeamsInput few;
        few.faces = input.faces;
        few.forcedSeams = seams;
        few.edgeCost = seamCosts(base, adjacency, weight, options);
        few.vertexDensity = density;
        // Progress: few seams 0 to 0.5, xatlas's charts for what it leaves (or all of it) 0.5
        // to 0.6, then the packing.
        FewSeamsCharts charts = fewSeamCharts(base, adjacency, few, mapped(0.0, 0.5, 1.0));
        if (charts.cancelled) {
            result.cancelled = true;
            return result;
        }
        if (charts.ok()) {
            charted.vertexUvs = std::move(charts.vertexUvs);
            charted.vertexChart = std::move(charts.vertexChart);
            charted.cornerVertex = std::move(charts.cornerVertex);
            charted.faceChart = std::move(charts.faceChart);
            if (!charts.leftOut.empty()) {
                // The pieces few seams could not chart well get xatlas's charts, scaled
                // from its texels to surface units like the rest.
                std::vector<uint8_t> keep(base.faceCount(), 0);
                for (const uint32_t f : charts.leftOut) {
                    keep[f] = 1;
                }
                const ChartInput rest = subset(input, keep);
                Charted more;
                float texels = 1.0f;
                if (const std::optional<std::string> failed =
                        xatlasCharts(base, rest, mapped(0.5, 0.6, 0.6), more, texels)) {
                    result.cancelled = failed->empty();
                    result.error = *failed;
                    return result;
                }
                scaleByDensity(base, rest.faces, more, density);
                const auto chartOffset = charts.charts;
                const auto vertexOffset = static_cast<uint32_t>(charted.vertexUvs.size());
                for (std::size_t v = 0; v < more.vertexUvs.size(); ++v) {
                    charted.vertexUvs.push_back(more.vertexUvs[v] / texels);
                    charted.vertexChart.push_back(
                        more.vertexChart[v] == kNone ? kNone : more.vertexChart[v] + chartOffset);
                }
                for (const uint32_t f : rest.faces) {
                    charted.faceChart[f] =
                        more.faceChart[f] == kNone ? kNone : more.faceChart[f] + chartOffset;
                    const Face& face = base.faces[f];
                    for (uint32_t c = face.firstCorner; c < face.firstCorner + face.cornerCount; ++c) {
                        charted.cornerVertex[c] = more.cornerVertex[c] + vertexOffset;
                    }
                }
                result.repairedFaces = more.repaired;
                result.fallbackFaces = static_cast<uint32_t>(charts.leftOut.size());
            }
        } else {
            result.method = UnwrapMethod::Charts;
            result.fallback = charts.error;
        }
        if (result.method == UnwrapMethod::FewSeams) {
            // xatlas's packer works to fixed tolerances that suit its own texel units: the
            // charts go to it at about a 1024-texel square's area. Flattening does not keep
            // the area exactly, so the density reported is measured: UV area over surface
            // area, each face's surface weighted by its density factor squared.
            double area = 0.0;
            double surface = 0.0;
            for (const uint32_t f : input.faces) {
                const double factor = meanFactor(base, f, density);
                surface += faceArea(base, f) * factor * factor;
                const Face& face = base.faces[f];
                const Vec2 a = charted.vertexUvs[charted.cornerVertex[face.firstCorner]];
                for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
                    area += std::abs(
                        signedArea2(a, charted.vertexUvs[charted.cornerVertex[face.firstCorner + i]],
                                    charted.vertexUvs[charted.cornerVertex[face.firstCorner + i + 1]]));
                }
            }
            if (area > 0.0 && surface > 0.0) {
                const auto scale = static_cast<float>(1024.0 / std::sqrt(0.5 * area));
                for (Vec2& uv : charted.vertexUvs) {
                    uv = uv * scale;
                }
                passOneTexelsPerUnit = static_cast<float>(1024.0 / std::sqrt(surface));
            }
        }
    }
    if (result.method == UnwrapMethod::Charts) {
        if (const std::optional<std::string> failed = xatlasCharts(
                base, input, options.method == UnwrapMethod::FewSeams ? mapped(0.5, 0.6, 0.6) : progress,
                charted, passOneTexelsPerUnit)) {
            result.cancelled = failed->empty();
            result.error = *failed;
            return result;
        }
        scaleByDensity(base, input.faces, charted, density);
        result.repairedFaces = charted.repaired;
    }
    orientCharts(base, input, charted, symmetric);

    // Pass 2: packing, over the chart vertices the corners use.
    std::vector<uint32_t> compact(charted.vertexUvs.size(), kNone);
    PackInput pack;
    for (const uint32_t f : input.faces) {
        const Face& face = base.faces[f];
        for (uint32_t c = 0; c < face.cornerCount; ++c) {
            uint32_t& index = compact[charted.cornerVertex[face.firstCorner + c]];
            if (index == kNone) {
                index = static_cast<uint32_t>(pack.uvs.size());
                pack.uvs.push_back(charted.vertexUvs[charted.cornerVertex[face.firstCorner + c]]);
            }
        }
        if (charted.faceChart[f] == kNone) {
            continue;
        }
        for (uint32_t i = 1; i + 1 < face.cornerCount; ++i) {
            for (const uint32_t c : {0u, i, i + 1}) {
                pack.triangles.push_back(compact[charted.cornerVertex[face.firstCorner + c]]);
            }
            pack.triangleCharts.push_back(charted.faceChart[f]);
        }
    }
    // Symmetry packs at double width into a tile `margin` texels narrower, so after
    // halving every chart keeps `margin` from its mirror image across the centre line.
    PackSettings settings;
    settings.resolution = symmetric ? options.resolution - options.margin : options.resolution;
    settings.margin = symmetric ? 2 * options.margin : options.margin;
    settings.tiles = options.tiles;
    settings.rotate = !symmetric;
    const auto packProgress = [&progress](double fraction) {
        return !progress || progress(0.6 + 0.4 * fraction);
    };
    const Packed packed = packCharts(pack, settings, packProgress);
    if (packed.cancelled) {
        result.cancelled = true;
        return result;
    }
    if (!packed.error.empty()) {
        result.error = packed.error;
        return result;
    }

    // Final UVs: tile offsets (core/image/udim.h), the halving, the mirrored half.
    const float scale = static_cast<float>(settings.resolution) / static_cast<float>(options.resolution);
    result.uvs.assign(base.corners.size(), Vec2{});
    for (const uint32_t f : input.faces) {
        const Face& face = base.faces[f];
        for (uint32_t c = 0; c < face.cornerCount; ++c) {
            const uint32_t v = compact[charted.cornerVertex[face.firstCorner + c]];
            const std::optional<UdimCoordinates> tile = udimCoordinates(kFirstUdim + packed.tiles[v]);
            const Vec2 uv = packed.uvs[v] * scale;
            result.uvs[face.firstCorner + c] =
                Vec2{(symmetric ? 0.5f * uv.x : uv.x) + static_cast<float>(tile->u),
                     uv.y + static_cast<float>(tile->v)};
        }
    }
    std::unordered_set<uint32_t> chartsUsed;
    std::unordered_set<uint32_t> chartsMirrored;
    for (const uint32_t f : input.faces) {
        if (charted.faceChart[f] != kNone) {
            chartsUsed.insert(charted.faceChart[f]);
        }
    }
    if (symmetric) {
        for (uint32_t f = 0; f < base.faceCount(); ++f) {
            const uint32_t source = halves.source[f];
            if (source == MirrorHalves::kUnwrapped) {
                continue;
            }
            const Face& to = base.faces[f];
            const Face& from = base.faces[source];
            const uint32_t n = to.cornerCount;
            for (uint32_t j = 0; j < n; ++j) {
                const Vec2 uv = result.uvs[from.firstCorner + j];
                const float tileU = std::floor(uv.x);
                result.uvs[to.firstCorner + (halves.cornerKey[f] + n - j) % n] =
                    Vec2{2.0f * tileU + 1.0f - uv.x, uv.y};
            }
            if (charted.faceChart[source] != kNone) {
                chartsMirrored.insert(charted.faceChart[source]);
            }
        }
        result.mirroredFaces = halves.mirroredFaces;
    }
    result.charts = static_cast<uint32_t>(chartsUsed.size() + chartsMirrored.size());
    result.tilesUsed = packed.tilesUsed;
    // Pass 2's density is per pass 1 unit, and its texels are the tile's.
    result.texelsPerUnit = passOneTexelsPerUnit * packed.texelsPerUnit;
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return result;
}

} // namespace cumadh::uv
