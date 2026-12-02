#include "uv/uv_pack.h"

#include "uv/xatlas_support.h"

#include <xatlas.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace cumadh::uv {
namespace {

// The share of a tile charts are first assumed to fill, for the first density tried.
constexpr double kFirstGuessFill = 0.6;
// Bracketing steps (x 1.25 each) and halvings of the bracket after it: the density found is
// within 3 % of the densest that fits (1.25^(1/8)), in about six packings.
constexpr double kBracketStep = 1.25;
constexpr int kMaxBracketSteps = 32;
constexpr int kBisections = 3;
// A packing whose charts cover less than this share of the area asked for was shrunk by
// xatlas (sub-texel fitting moves area by far less).
constexpr double kShrunk = 0.97;

double triangleArea(Vec2 a, Vec2 b, Vec2 c) {
    return 0.5 * std::abs(static_cast<double>(b.x - a.x) * (c.y - a.y) -
                          static_cast<double>(c.x - a.x) * (b.y - a.y));
}

} // namespace

int paddingForMargin(int margin) {
    // xatlas dilates every chart's texels by its padding and places charts so that no two
    // dilated images share a texel, so neighbours end up about twice the padding apart,
    // plus the texels their conservative rasterisation adds (measured on the test head at
    // 1 k: padding 1, 3 and 4 left at least 4.0, 8.1 and 10.2 texels). Half the margin,
    // rounded up.
    // Checked by tests/uv "Packing keeps the margin between charts".
    return margin <= 0 ? 0 : (margin + 1) / 2;
}

Packed packCharts(const PackInput& input, const PackSettings& settings,
                  const std::function<bool(double)>& progress) {
    Packed result;
    if (input.uvs.empty() || input.triangles.empty() || input.triangles.size() % 3 != 0 ||
        input.triangleCharts.size() != input.triangles.size() / 3) {
        result.error = "there are no charts to pack";
        return result;
    }
    if (settings.resolution < 16 || settings.tiles < 1 || settings.margin < 0) {
        result.error = "the packing settings are out of range";
        return result;
    }
    AtlasHandle atlas;
    xatlas::UvMeshDecl decl;
    decl.vertexUvData = input.uvs.data();
    decl.vertexStride = sizeof(Vec2);
    decl.vertexCount = static_cast<uint32_t>(input.uvs.size());
    decl.indexData = input.triangles.data();
    decl.indexCount = static_cast<uint32_t>(input.triangles.size());
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    decl.faceMaterialData = input.triangleCharts.data();
    if (const xatlas::AddMeshError added = xatlas::AddUvMesh(atlas.get(), decl);
        added != xatlas::AddMeshError::Success) {
        result.error = std::string("xatlas refused the charts: ") + xatlas::StringForEnum(added);
        return result;
    }
    ProgressRange range(progress);
    xatlas::SetProgressCallback(atlas.get(), &ProgressRange::callback, &range);
    range.set(0.0, 0.05);
    xatlas::ComputeCharts(atlas.get());
    if (range.cancelled()) {
        result.cancelled = true;
        return result;
    }

    double area = 0.0;
    for (std::size_t t = 0; t < input.triangles.size(); t += 3) {
        area += triangleArea(input.uvs[input.triangles[t]], input.uvs[input.triangles[t + 1]],
                             input.uvs[input.triangles[t + 2]]);
    }
    if (!(area > 0.0)) {
        result.error = "the charts have no area";
        return result;
    }
    const double side = settings.resolution;
    const int tiles = settings.tiles;
    xatlas::PackOptions options;
    options.resolution = static_cast<uint32_t>(settings.resolution);
    options.padding = static_cast<uint32_t>(paddingForMargin(settings.margin));
    options.bilinear = true;
    options.blockAlign = false;
    options.bruteForce = false;
    options.createImage = false;
    // xatlas's "rotate charts" transposes a chart (a mirror image, which would turn its
    // texture over); turning a chart to its bounding box's axis is a true rotation.
    options.rotateCharts = false;
    options.rotateChartsToAxis = settings.rotate;

    // The densest packing that fits the tiles: bracket, then halve the bracket.
    const int totalSteps = kMaxBracketSteps + kBisections + 1;
    int step = 0;
    double packedAt = 0.0; // the density of the packing the atlas holds
    const auto pack = [&](double density) {
        packedAt = density;
        range.set(0.05 + 0.95 * step / totalSteps, 0.95 / totalSteps);
        ++step;
        options.texelsPerUnit = static_cast<float>(density);
        xatlas::PackCharts(atlas.get(), options);
        // xatlas shrinks a chart too big for a tile until it fits, silently: a packing
        // with less area than the density asks for has a chart that does not fit.
        const xatlas::Mesh& packed = atlas.get()->meshes[0];
        double packedArea = 0.0;
        for (uint32_t i = 0; i + 2 < packed.indexCount; i += 3) {
            const xatlas::Vertex* v[3] = {&packed.vertexArray[packed.indexArray[i]],
                                          &packed.vertexArray[packed.indexArray[i + 1]],
                                          &packed.vertexArray[packed.indexArray[i + 2]]};
            packedArea += triangleArea(Vec2{v[0]->uv[0], v[0]->uv[1]}, Vec2{v[1]->uv[0], v[1]->uv[1]},
                                       Vec2{v[2]->uv[0], v[2]->uv[1]});
        }
        if (packedArea < kShrunk * area * density * density) {
            return tiles + 1;
        }
        return static_cast<int>(std::max(1u, atlas.get()->atlasCount));
    };
    double fits = 0.0;
    double tooDense = std::numeric_limits<double>::infinity();
    double density = std::sqrt(kFirstGuessFill * tiles * side * side / area);
    for (int i = 0; i < kMaxBracketSteps && (fits == 0.0 || std::isinf(tooDense)); ++i) {
        const int used = pack(density);
        if (range.cancelled()) {
            result.cancelled = true;
            return result;
        }
        if (used <= tiles) {
            fits = density;
            density *= kBracketStep;
        } else {
            tooDense = density;
            density /= kBracketStep;
        }
    }
    if (fits == 0.0) {
        result.error =
            "the charts do not fit in " + std::to_string(tiles) + (tiles == 1 ? " tile" : " tiles");
        return result;
    }
    for (int i = 0; i < kBisections && !std::isinf(tooDense); ++i) {
        const double middle = std::sqrt(fits * tooDense);
        if (pack(middle) <= tiles) {
            fits = middle;
        } else {
            tooDense = middle;
        }
        if (range.cancelled()) {
            result.cancelled = true;
            return result;
        }
    }
    // Keep the densest packing that fitted: the atlas holds the last one made.
    result.tilesUsed =
        packedAt == fits ? static_cast<int>(std::max(1u, atlas.get()->atlasCount)) : pack(fits);
    if (range.cancelled()) {
        result.cancelled = true;
        return result;
    }
    result.texelsPerUnit = static_cast<float>(fits);

    const xatlas::Atlas& packed = *atlas.get();
    if (packed.meshCount != 1 || packed.meshes[0].vertexCount != input.uvs.size() || packed.width == 0 ||
        packed.height == 0) {
        result.error = "xatlas returned an unexpected packing";
        return result;
    }
    const xatlas::Mesh& mesh = packed.meshes[0];
    result.uvs.resize(input.uvs.size());
    result.tiles.resize(input.uvs.size(), 0);
    const float width = static_cast<float>(packed.width);
    const float height = static_cast<float>(packed.height);
    for (std::size_t v = 0; v < input.uvs.size(); ++v) {
        const xatlas::Vertex& vertex = mesh.vertexArray[v];
        if (vertex.atlasIndex < 0) {
            continue; // in no chart (a vertex no triangle uses, or a degenerate triangle's)
        }
        result.uvs[v] = Vec2{vertex.uv[0] / width, vertex.uv[1] / height};
        result.tiles[v] = vertex.atlasIndex;
    }
    return result;
}

} // namespace cumadh::uv
