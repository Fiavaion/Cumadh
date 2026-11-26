#include "uv/uv_symmetry.h"

#include "core/mesh/topological_mirror.h"

namespace cumadh::uv {
namespace {

constexpr uint32_t kNone = MirrorMap::kNone;

float axisCoordinate(Vec3 p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

} // namespace

MirrorHalves splitHalves(const Mesh& mesh, const Adjacency& adjacency, int axis) {
    MirrorHalves halves;
    const uint32_t faceCount = mesh.faceCount();
    halves.source.assign(faceCount, MirrorHalves::kUnwrapped);
    halves.cornerKey.assign(faceCount, 0);
    const MirrorResult found = detectCentreEdge(mesh, axis);
    if (!found.ok()) {
        halves.error = found.error;
        halves.unpairedFaces = faceCount;
        return halves;
    }
    const MirrorMap& map = found.map;
    halves.vertexMirror = map.vertex;
    const auto paired = [&map](uint32_t f) { return map.face[f] != kNone && map.face[f] != f; };
    const auto onCentre = [&map](uint32_t v) { return map.vertex[v] == v; };

    // Groups of paired faces, flooded across edges off the centre line.
    std::vector<uint32_t> group(faceCount, kNone);
    std::vector<uint32_t> firstFace; // per group
    std::vector<uint32_t> queue;
    for (uint32_t start = 0; start < faceCount; ++start) {
        if (!paired(start) || group[start] != kNone) {
            continue;
        }
        const auto id = static_cast<uint32_t>(firstFace.size());
        firstFace.push_back(start);
        group[start] = id;
        queue.assign(1, start);
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const std::span<const uint32_t> corners = mesh.faceVertices(queue[i]);
            for (std::size_t j = 0; j < corners.size(); ++j) {
                const uint32_t a = corners[j];
                const uint32_t b = corners[(j + 1) % corners.size()];
                if (onCentre(a) && onCentre(b)) {
                    continue;
                }
                const std::optional<uint32_t> edge = adjacency.findEdge(a, b);
                if (!edge) {
                    continue;
                }
                for (const uint32_t g : adjacency.facesAroundEdge(*edge)) {
                    if (paired(g) && group[g] == kNone) {
                        group[g] = id;
                        queue.push_back(g);
                    }
                }
            }
        }
    }

    // Which group of each mirrored pair is unwrapped: the one more on the positive side.
    const auto groupCount = static_cast<uint32_t>(firstFace.size());
    std::vector<double> side(groupCount, 0.0);
    for (uint32_t f = 0; f < faceCount; ++f) {
        if (group[f] == kNone) {
            continue;
        }
        for (const uint32_t v : mesh.faceVertices(f)) {
            side[group[f]] += axisCoordinate(mesh.positions[v], axis);
        }
    }
    std::vector<uint8_t> unwrapped(groupCount, 0);
    std::vector<uint8_t> selfMirrored(groupCount, 0);
    for (uint32_t g = 0; g < groupCount; ++g) {
        const uint32_t image = group[map.face[firstFace[g]]];
        if (image == g) {
            selfMirrored[g] = 1;
        } else if (side[g] > side[image] || (side[g] == side[image] && g < image)) {
            unwrapped[g] = 1;
        }
    }
    for (uint32_t f = 0; f < faceCount; ++f) {
        const uint32_t g = group[f];
        if (g == kNone || selfMirrored[g] || unwrapped[g]) {
            halves.unpairedFaces += (g == kNone || selfMirrored[g]) ? 1 : 0;
            continue;
        }
        // f copies its mirror face m: corner j of m goes to corner (key(m) - j) mod n of f.
        const uint32_t m = map.face[f];
        halves.source[f] = m;
        halves.cornerKey[f] = map.cornerKey[m];
        ++halves.mirroredFaces;
    }
    return halves;
}

} // namespace cumadh::uv
