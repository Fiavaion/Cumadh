#include "bake/displacement_layer.h"

#include "bake/target_surface.h"
#include "core/math/parallel_for.h"
#include "core/multires/multires_mesh.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace cumadh::bake {

namespace {

constexpr uint32_t kNoCorner = std::numeric_limits<uint32_t>::max();
constexpr int32_t kNoTile = -1;
// Vertices per batch between cancellation and progress checks.
constexpr std::size_t kBatch = std::size_t{1} << 16;
// Share of the progress bar the target surface takes (it cannot report its own).
constexpr double kSurfaceShare = 0.4;

uint32_t channelsFor(DisplacementKind kind) { return kind == DisplacementKind::Scalar ? 1u : 3u; }

bool checkInput(const MultiresMesh& mesh, std::span<const DisplacementTile> tiles,
                const DisplacementLayerSettings& settings, std::string& error) {
    if (settings.level == 0 || settings.level >= mesh.levelCount()) {
        error = "a layer needs a level above the base (level 1 or higher) that exists";
        return false;
    }
    if (settings.baseLevel >= settings.level) {
        error = "the level the map was made on must be below the level the layer goes on";
        return false;
    }
    const Mesh& base = mesh.level(settings.baseLevel);
    if (base.corners.empty() || base.uvs.size() != base.corners.size()) {
        error = "the model has no UVs, and a displacement map is placed by UVs";
        return false;
    }
    if (!mesh.isCurrent(settings.level)) {
        error = "level " + std::to_string(settings.level) + " waits to be updated after an edit below it";
        return false;
    }
    if (tiles.empty()) {
        error = "no map image was given";
        return false;
    }
    const uint32_t channels = channelsFor(settings.kind);
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        const DisplacementTile& tile = tiles[i];
        const std::string name = "tile " + std::to_string(tile.udim);
        if (!validUdim(tile.udim)) {
            error = name + " is not a UDIM tile (1001-9999)";
            return false;
        }
        if (tile.image.empty()) {
            error = name + " has no pixels";
            return false;
        }
        if (static_cast<uint32_t>(tile.image.channels()) < channels) {
            error = name + " has " + std::to_string(tile.image.channels()) +
                    (tile.image.channels() == 1 ? " channel" : " channels") +
                    "; a vector displacement map needs three (red, green, blue)";
            return false;
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (tiles[j].udim == tile.udim) {
                error = name + " is given twice";
                return false;
            }
        }
    }
    return true;
}

// Per face of `mesh`: the index in `tiles` of the image of the UDIM tile its UV centroid
// lies in (what extraction bakes a face into), or kNoTile.
std::vector<int32_t> faceTiles(const Mesh& mesh, std::span<const DisplacementTile> tiles) {
    std::vector<int32_t> byUdim(static_cast<std::size_t>(kLastUdim - kFirstUdim + 1), kNoTile);
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        byUdim[static_cast<std::size_t>(tiles[i].udim - kFirstUdim)] = static_cast<int32_t>(i);
    }
    std::vector<int32_t> out(mesh.faceCount(), kNoTile);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const Face& face = mesh.faces[f];
        if (face.cornerCount == 0) {
            continue;
        }
        Vec2 centre{};
        for (uint32_t k = 0; k < face.cornerCount; ++k) {
            centre = centre + mesh.uvs[face.firstCorner + k];
        }
        centre = centre / static_cast<float>(face.cornerCount);
        if (!std::isfinite(centre.x) || !std::isfinite(centre.y) || std::fabs(centre.x) > 1e6f ||
            std::fabs(centre.y) > 1e6f) {
            continue;
        }
        if (const std::optional<int> udim =
                udimTile(static_cast<int>(std::floor(centre.x)), static_cast<int>(std::floor(centre.y)))) {
            out[f] = byUdim[static_cast<std::size_t>(*udim - kFirstUdim)];
        }
    }
    return out;
}

// The vertices' corners, ascending, as compressed rows.
struct VertexCorners {
    std::vector<uint32_t> start; // vertexCount + 1
    std::vector<uint32_t> corners;
};

VertexCorners vertexCorners(const Mesh& mesh) {
    VertexCorners out;
    out.start.assign(std::size_t{mesh.vertexCount()} + 1, 0);
    for (const uint32_t v : mesh.corners) {
        ++out.start[std::size_t{v} + 1];
    }
    for (std::size_t v = 0; v < mesh.vertexCount(); ++v) {
        out.start[v + 1] += out.start[v];
    }
    out.corners.resize(mesh.corners.size());
    std::vector<uint32_t> next(out.start.begin(), out.start.end() - 1);
    for (uint32_t c = 0; c < mesh.corners.size(); ++c) {
        out.corners[next[mesh.corners[c]]++] = c;
    }
    return out;
}

struct Context {
    const TargetSurface& surface;
    std::span<const DisplacementTile> tiles;
    const DisplacementLayerSettings& settings;
    const std::vector<int32_t>& cornerTile;    // per corner: index in tiles, or kNoTile
    const std::vector<uint32_t>& cornerInTris; // per corner: its first triangle corner
    const VertexCorners& rows;
};

// The object-space displacement the map asks of corner `c` (which has a tile).
Vec3 cornerDisplacement(const Context& context, uint32_t c, uint64_t& nonFinite) {
    const uint32_t triangleCorner = context.cornerInTris[c];
    Vec3 bary{};
    (triangleCorner % 3 == 0 ? bary.x : triangleCorner % 3 == 1 ? bary.y : bary.z) = 1.0f;
    const TargetSample sample = sampleTarget(context.surface, triangleCorner / 3, bary);
    const DisplacementLayerSettings& settings = context.settings;
    float value[3] = {0.0f, 0.0f, 0.0f};
    const uint32_t channels = channelsFor(settings.kind);
    sampleDisplacementTile(context.tiles[static_cast<std::size_t>(context.cornerTile[c])],
                           context.surface.mesh.uvs[c], channels, value, nonFinite);
    for (uint32_t ch = 0; ch < channels; ++ch) {
        value[ch] = (value[ch] - settings.midpoint) * settings.scale;
    }
    if (settings.kind == DisplacementKind::Scalar) {
        return normalize(sample.frame.normal) * value[0];
    }
    return decodeVectorDisplacement(settings.space, {value[0], value[1], value[2]}, sample,
                                    settings.objectToWorld);
}

// Vertex v's displacement: the mean over its distinct (UV, tile) corners that have an
// image; `found` false if none has.
Vec3 vertexDisplacement(const Context& context, uint32_t v, bool& found, uint64_t& nonFinite) {
    const std::vector<Vec2>& uvs = context.surface.mesh.uvs;
    const uint32_t first = context.rows.start[v];
    const uint32_t last = context.rows.start[std::size_t{v} + 1];
    Vec3 sum{};
    uint32_t count = 0;
    for (uint32_t k = first; k < last; ++k) {
        const uint32_t c = context.rows.corners[k];
        const int32_t tile = context.cornerTile[c];
        if (tile == kNoTile || context.cornerInTris[c] == kNoCorner) {
            continue;
        }
        bool seen = false;
        for (uint32_t j = first; j < k && !seen; ++j) {
            const uint32_t earlier = context.rows.corners[j];
            seen = context.cornerTile[earlier] == tile && context.cornerInTris[earlier] != kNoCorner &&
                   uvs[earlier] == uvs[c];
        }
        if (seen) {
            continue;
        }
        sum = count == 0 ? cornerDisplacement(context, c, nonFinite)
                         : sum + cornerDisplacement(context, c, nonFinite);
        ++count;
    }
    found = count > 0;
    return count <= 1 ? sum : sum / static_cast<float>(count);
}

} // namespace

void sampleDisplacementTile(const DisplacementTile& tile, Vec2 uv, uint32_t channels, float* out,
                            uint64_t& nonFinite) {
    const Image& image = tile.image;
    const std::optional<UdimCoordinates> at = udimCoordinates(tile.udim);
    const float x = (uv.x - static_cast<float>(at ? at->u : 0)) * static_cast<float>(image.width()) - 0.5f;
    const float y =
        (static_cast<float>(at ? at->v : 0) + 1.0f - uv.y) * static_cast<float>(image.height()) - 0.5f;
    if (!std::isfinite(x) || !std::isfinite(y)) {
        std::fill(out, out + channels, 0.0f);
        return;
    }
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const float tx = x - fx;
    const float ty = y - fy;
    const auto index = [](float p, int size) {
        return static_cast<int>(std::clamp(p, 0.0f, static_cast<float>(size - 1)));
    };
    const int x0 = index(fx, image.width());
    const int x1 = index(fx + 1.0f, image.width());
    const int y0 = index(fy, image.height());
    const int y1 = index(fy + 1.0f, image.height());
    const auto read = [&image, &nonFinite](int px, int py, uint32_t c) {
        const float s = image.sample(px, py, static_cast<int>(c));
        if (!std::isfinite(s)) {
            ++nonFinite;
            return 0.0f;
        }
        return s;
    };
    for (uint32_t c = 0; c < channels; ++c) {
        const float top = read(x0, y0, c) * (1.0f - tx) + read(x1, y0, c) * tx;
        const float bottom = read(x0, y1, c) * (1.0f - tx) + read(x1, y1, c) * tx;
        out[c] = top * (1.0f - ty) + bottom * ty;
    }
}

DisplacementLayerResult displacementLayer(const MultiresMesh& mesh, std::span<const DisplacementTile> tiles,
                                          const DisplacementLayerSettings& settings,
                                          const BakeControl& control) {
    DisplacementLayerResult result;
    if (!checkInput(mesh, tiles, settings, result.error)) {
        return result;
    }
    const auto cancelled = [&control] { return control.cancel != nullptr && control.cancel->load(); };
    const auto progress = [&control](double fraction) {
        if (control.progress) {
            control.progress(fraction);
        }
    };

    // The surface the map was extracted against (ADR-016, target_surface.h).
    TargetSurface surface;
    std::string error;
    const auto steps = static_cast<uint32_t>(settings.level - settings.baseLevel);
    if (!buildTargetSurface(mesh.level(settings.baseLevel), steps, settings.smoothUVs, surface, error)) {
        result.error = "the map's surface cannot be built: " + error;
        return result;
    }
    const Mesh& level = mesh.level(settings.level);
    if (surface.mesh.vertexCount() != level.vertexCount() || surface.mesh.corners != level.corners) {
        result.error = "level " + std::to_string(settings.level) + " is not level " +
                       std::to_string(settings.baseLevel) + " subdivided";
        return result;
    }
    if (cancelled()) {
        result.cancelled = true;
        return result;
    }
    progress(kSurfaceShare);

    const std::vector<int32_t> facesTile = faceTiles(surface.mesh, tiles);
    std::vector<int32_t> cornerTile(surface.mesh.corners.size(), kNoTile);
    for (uint32_t f = 0; f < surface.mesh.faceCount(); ++f) {
        const Face& face = surface.mesh.faces[f];
        std::fill_n(cornerTile.begin() + face.firstCorner, face.cornerCount, facesTile[f]);
    }
    std::vector<uint32_t> cornerInTris(surface.mesh.corners.size(), kNoCorner);
    for (std::size_t t = 0; t < surface.triangles.corners.size(); ++t) {
        uint32_t& slot = cornerInTris[surface.triangles.corners[t]];
        if (slot == kNoCorner) {
            slot = static_cast<uint32_t>(t);
        }
    }
    const VertexCorners rows = vertexCorners(surface.mesh);
    const Context context{surface, tiles, settings, cornerTile, cornerInTris, rows};
    const std::vector<TangentFrame>& frames = mesh.levelData(settings.level).frames;

    const std::size_t vertexCount = level.vertexCount();
    result.offsets = SparseOffsets(vertexCount);
    std::vector<Vec3> local(std::min(kBatch, vertexCount));
    std::vector<uint8_t> found(local.size());
    std::atomic<uint64_t> nonFinite = 0;
    for (std::size_t start = 0; start < vertexCount; start += kBatch) {
        if (cancelled()) {
            result.cancelled = true;
            result.offsets = SparseOffsets();
            return result;
        }
        const std::size_t count = std::min(kBatch, vertexCount - start);
        parallelFor(count, 4096, [&](std::size_t begin, std::size_t end) {
            uint64_t bad = 0;
            for (std::size_t i = begin; i < end; ++i) {
                const auto v = static_cast<uint32_t>(start + i);
                bool any = false;
                const Vec3 world = vertexDisplacement(context, v, any, bad);
                found[i] = any ? 1 : 0;
                local[i] = isNonZero(world) ? frames[v].toLocal(world) : Vec3{};
            }
            nonFinite += bad;
        });
        for (std::size_t i = 0; i < count; ++i) {
            const auto v = static_cast<uint32_t>(start + i);
            if (found[i] == 0 && rows.start[v] != rows.start[std::size_t{v} + 1]) {
                ++result.verticesWithoutMap;
            }
            if (isNonZero(local[i])) {
                result.offsets.write(v) = local[i];
                ++result.movedVertices;
                result.largestOffset = std::max(result.largestOffset, length(local[i]));
            }
        }
        const std::size_t done = start + count;
        progress(done == vertexCount ? 1.0
                                     : kSurfaceShare + (1.0 - kSurfaceShare) * static_cast<double>(done) /
                                                           static_cast<double>(vertexCount));
    }
    result.nonFiniteSamples = nonFinite.load();
    result.ok = true;
    return result;
}

// ---- ImportLayerCommand ---------------------------------------------------------------

ImportLayerCommand::ImportLayerCommand(MultiresMesh& mesh, std::size_t level, std::string name,
                                       SparseOffsets offsets)
    : LayerCommand(mesh, level, "Import displacement layer") {
    SculptLayer layer;
    layer.name = std::move(name);
    layer.offsets = std::move(offsets);
    m_held = std::move(layer);
}

bool ImportLayerCommand::redo() {
    if (!m_held || m_level >= m_mesh->levelCount() ||
        m_held->offsets.vertexCount() != m_mesh->level(m_level).positions.size()) {
        return false;
    }
    LayerStack* stack = begin();
    if (stack == nullptr) {
        return false;
    }
    if (m_id == kBaseDetail) { // the first time: take the stack's next id
        m_id = stack->nextId;
        m_nextIdBefore = stack->nextId;
        m_held->id = m_id;
    }
    stack->layers.push_back(std::move(*m_held));
    m_held.reset();
    stack->nextId = m_id + 1;
    m_index = stack->layers.size() - 1;
    refresh(layerInfluence(stack->layers[m_index]));
    return true;
}

void ImportLayerCommand::undo() {
    LayerStack* stack = begin();
    if (stack == nullptr || m_index >= stack->layers.size()) {
        return;
    }
    m_held = std::move(stack->layers[m_index]);
    stack->layers.erase(stack->layers.begin() + static_cast<std::ptrdiff_t>(m_index));
    stack->nextId = m_nextIdBefore;
    refresh(layerInfluence(*m_held));
}

std::size_t ImportLayerCommand::byteSize() const {
    return sizeof(*this) + commonBytes() +
           (m_held ? m_held->offsets.byteSize() + m_held->name.capacity() : 0);
}

} // namespace cumadh::bake
