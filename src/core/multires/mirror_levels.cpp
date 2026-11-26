#include "core/multires/mirror_levels.h"

#include "core/multires/multires_mesh.h"

#include <utility>

namespace cumadh {
namespace {

constexpr uint32_t kNone = MirrorMap::kNone;

} // namespace

MirrorResult subdivideMirror(const Mesh& coarse, const MirrorMap& coarseMap, const Mesh& fine) {
    MirrorResult result;
    if (coarseMap.face.size() != coarse.faceCount() || fine.faceCount() != coarse.corners.size()) {
        result.error = "the level above does not have one quad per corner of the level below";
        return result;
    }
    MirrorMap& map = result.map;
    map.vertex.assign(fine.vertexCount(), kNone);
    map.face.assign(fine.faceCount(), kNone);
    map.cornerKey.assign(fine.faceCount(), 0);

    const auto setVertex = [&](uint32_t v, uint32_t w) {
        for (const auto& [x, y] : {std::pair{v, w}, std::pair{w, v}}) {
            if (map.vertex[x] != kNone && map.vertex[x] != y) {
                return false;
            }
        }
        map.vertex[v] = w;
        map.vertex[w] = v;
        return true;
    };

    for (uint32_t f = 0; f < coarse.faceCount(); ++f) {
        const uint32_t g = coarseMap.face[f];
        if (g == kNone) {
            continue;
        }
        const Face& ff = coarse.faces[f];
        const Face& gf = coarse.faces[g];
        const uint32_t n = ff.cornerCount;
        if (gf.cornerCount != n || ff.firstCorner + n > fine.faceCount() ||
            gf.firstCorner + n > fine.faceCount()) {
            result.error = "the level's faces are not the children of the level below";
            result.map = {};
            return result;
        }
        for (uint32_t j = 0; j < n; ++j) {
            const uint32_t s = (coarseMap.cornerKey[f] + n - j % n) % n; // (k - j) mod n
            const uint32_t child = ff.firstCorner + j;
            const uint32_t mirrorChild = gf.firstCorner + s;
            const std::span<const uint32_t> cv = fine.faceVertices(child);
            const std::span<const uint32_t> mv = fine.faceVertices(mirrorChild);
            if (cv.size() != 4 || mv.size() != 4) {
                result.error = "the level above is not all quads";
                result.map = {};
                return result;
            }
            const uint32_t p = n == 4 ? j : 0;
            const uint32_t pm = n == 4 ? s : 0;
            for (uint32_t r = 0; r < 4; ++r) {
                if (!setVertex(cv[(p + r) % 4], mv[(pm + 4 - r) % 4])) {
                    result.error = "subdivided mirror is inconsistent (unexpected child layout)";
                    result.map = {};
                    return result;
                }
            }
            map.face[child] = mirrorChild;
            map.cornerKey[child] = static_cast<uint8_t>((p + pm) % 4);
        }
    }
    for (uint32_t v = 0; v < map.vertex.size(); ++v) {
        if (map.vertex[v] != kNone) {
            ++map.mappedVertices;
            map.centreVertices += map.vertex[v] == v ? 1u : 0u;
        }
    }
    return result;
}

LevelMirrors::LevelMirrors(const Mesh& base, MirrorMap baseMap)
    : m_faces(base.faces), m_corners(base.corners), m_vertexCount(base.vertexCount()),
      m_base(std::move(baseMap)) {}

bool LevelMirrors::matches(const Mesh& base) const {
    return base.vertexCount() == m_vertexCount && base.faces == m_faces && base.corners == m_corners;
}

const MirrorMap* LevelMirrors::forLevel(const MultiresMesh& mesh, std::size_t index, std::string* error) {
    const auto fail = [&](std::string why) -> const MirrorMap* {
        if (error != nullptr) {
            *error = std::move(why);
        }
        return nullptr;
    };
    if (index >= mesh.levelCount()) {
        return fail("no such level");
    }
    if (!matches(mesh.base())) {
        return fail("the base mesh is not the one the mirror was built for");
    }
    while (m_above.size() < index) {
        const std::size_t below = m_above.size();
        const MirrorMap& belowMap = m_above.empty() ? m_base : m_above.back();
        MirrorResult next = subdivideMirror(mesh.level(below), belowMap, mesh.level(below + 1));
        if (!next.ok()) {
            return fail(next.error);
        }
        m_above.push_back(std::move(next.map));
    }
    return index == 0 ? &m_base : &m_above[index - 1];
}

} // namespace cumadh
