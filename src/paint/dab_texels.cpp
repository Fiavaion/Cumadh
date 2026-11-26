#include "paint/dab_texels.h"

#include "core/math/worker_pool.h"
#include "core/mesh/mesh.h"

#include <algorithm>

namespace cumadh::paint {
namespace {

// Faces per task when the triangles are built on the pool.
constexpr std::size_t kParallelFaces = 512;

} // namespace

void dabPlane(const DabTriangles& dab, Vec3 fallback, Vec3& normal, Vec3& position) {
    Vec3 normalSum;
    Vec3 centroidSum;
    float areaSum = 0.0f;
    for (const UvTriangle& tri : dab.triangles()) {
        const Vec3 c = cross(tri.p[1] - tri.p[0], tri.p[2] - tri.p[0]);
        const float area = length(c);
        normalSum += c;
        centroidSum += (tri.p[0] + tri.p[1] + tri.p[2]) * (area / 3.0f);
        areaSum += area;
    }
    normal = normalize(normalSum);
    position = areaSum > 0.0f ? centroidSum / areaSum : fallback;
}

void DabTriangles::build(const Mesh& level, std::span<const uint32_t> faces, int side, int padding,
                         WorkerPool* pool) {
    m_side = side;
    m_padding = std::max(padding, 0);
    m_triangles.clear();
    m_tiles.clear();
    m_starts.clear();
    m_binned.clear();
    if (level.uvs.size() != level.corners.size()) {
        m_starts.push_back(0);
        return;
    }

    // 1. The fan triangles of every face, each at a slot fixed by the faces before it, so
    //    the pool fills them in any order with the same result. A triangle without texels
    //    (degenerate in UV, outside every UDIM tile) keeps area 0 and is not binned.
    m_firstTriangle.resize(faces.size() + 1);
    std::size_t count = 0;
    for (std::size_t i = 0; i < faces.size(); ++i) {
        m_firstTriangle[i] = static_cast<uint32_t>(count);
        const uint32_t corners = level.faces[faces[i]].cornerCount;
        count += corners >= 3 ? corners - 2 : 0;
    }
    m_firstTriangle[faces.size()] = static_cast<uint32_t>(count);
    m_triangles.assign(count, UvTriangle{});
    const auto fill = [&](std::size_t begin, std::size_t end) {
        std::vector<UvTriangle> scratch;
        for (std::size_t i = begin; i < end; ++i) {
            scratch.clear();
            appendFaceTriangles(level, faces[i], side, scratch);
            // appendFaceTriangles skips triangles without texels; put the others in the
            // face's slots in fan order and leave the rest empty.
            std::size_t slot = m_firstTriangle[i];
            for (const UvTriangle& tri : scratch) {
                m_triangles[slot++] = tri;
            }
        }
    };
    if (pool != nullptr) {
        pool->parallelFor(faces.size(), kParallelFaces, fill);
    } else {
        fill(0, faces.size());
    }

    // 2. Bin by counting sort over each UDIM tile's rectangle of tiles: the cells come out
    //    in TileKey order and each cell's triangles in triangle order, without a sort.
    const int tilesPerSide = side / kTileSide;
    using Bounds = UdimBounds;
    std::vector<Bounds>& udims = m_udimBounds;
    udims.clear();
    m_ranges.assign(count, TileRange{});
    for (std::size_t i = 0; i < count; ++i) {
        const UvTriangle& tri = m_triangles[i];
        if (tri.area == 0.0f) {
            continue;
        }
        const TexelRect r = texelBounds(tri.t, m_padding, side);
        if (r.empty()) {
            continue;
        }
        TileRange& range = m_ranges[i];
        range = {r.x0 / kTileSide, r.y0 / kTileSide, (r.x1 - 1) / kTileSide, (r.y1 - 1) / kTileSide, 1};
        auto it =
            std::find_if(udims.begin(), udims.end(), [&](const Bounds& b) { return b.udim == tri.udim; });
        if (it == udims.end()) {
            udims.push_back({tri.udim, range.x0, range.y0, range.x1, range.y1, 0});
        } else {
            it->x0 = std::min(it->x0, range.x0);
            it->y0 = std::min(it->y0, range.y0);
            it->x1 = std::max(it->x1, range.x1);
            it->y1 = std::max(it->y1, range.y1);
        }
    }
    std::sort(udims.begin(), udims.end(), [](const Bounds& a, const Bounds& b) { return a.udim < b.udim; });
    std::size_t cells = 0;
    for (Bounds& b : udims) {
        b.offset = cells;
        cells += static_cast<std::size_t>(b.x1 - b.x0 + 1) * static_cast<std::size_t>(b.y1 - b.y0 + 1);
    }
    m_counts.assign(cells + 1, 0);
    const auto forEachCell = [&](std::size_t i, auto&& body) {
        const TileRange& range = m_ranges[i];
        const int udim = m_triangles[i].udim;
        const Bounds& b =
            *std::find_if(udims.begin(), udims.end(), [&](const Bounds& u) { return u.udim == udim; });
        const int width = b.x1 - b.x0 + 1;
        for (int ty = range.y0; ty <= range.y1; ++ty) {
            for (int tx = range.x0; tx <= range.x1; ++tx) {
                body(b.offset + static_cast<std::size_t>((ty - b.y0) * width + (tx - b.x0)));
            }
        }
    };
    for (std::size_t i = 0; i < count; ++i) {
        if (m_ranges[i].valid != 0) {
            forEachCell(i, [&](std::size_t cell) { ++m_counts[cell + 1]; });
        }
    }
    for (std::size_t c = 0; c < cells; ++c) {
        m_counts[c + 1] += m_counts[c];
    }
    m_binned.resize(m_counts[cells]);
    m_cursor.assign(m_counts.begin(), m_counts.end() - 1);
    for (std::size_t i = 0; i < count; ++i) {
        if (m_ranges[i].valid != 0) {
            forEachCell(i, [&](std::size_t cell) { m_binned[m_cursor[cell]++] = static_cast<uint32_t>(i); });
        }
    }
    for (const Bounds& b : udims) {
        const int width = b.x1 - b.x0 + 1;
        for (int ty = b.y0; ty <= b.y1; ++ty) {
            for (int tx = b.x0; tx <= b.x1; ++tx) {
                const std::size_t cell =
                    b.offset + static_cast<std::size_t>((ty - b.y0) * width + (tx - b.x0));
                if (m_counts[cell + 1] > m_counts[cell]) {
                    m_tiles.push_back({b.udim, static_cast<uint32_t>(ty * tilesPerSide + tx)});
                    m_starts.push_back(m_counts[cell]);
                }
            }
        }
    }
    m_starts.push_back(static_cast<uint32_t>(m_binned.size()));
}

} // namespace cumadh::paint
