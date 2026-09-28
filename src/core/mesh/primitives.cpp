#include "core/mesh/primitives.h"

#include <algorithm>
#include <cmath>

namespace cre {
namespace {

constexpr double kTwoPi = 6.283185307179586;
constexpr float kBenchmarkTubeRatio = 1.0f / 3.0f;

} // namespace

Mesh makeTorus(uint32_t ringSegments, uint32_t tubeSegments, float ringRadius, float tubeRadius) {
    ringSegments = std::max(ringSegments, 3u);
    tubeSegments = std::max(tubeSegments, 3u);
    const std::size_t count = static_cast<std::size_t>(ringSegments) * tubeSegments;

    Mesh mesh;
    mesh.positions.reserve(count);
    for (uint32_t i = 0; i < ringSegments; ++i) {
        const double u = kTwoPi * i / ringSegments;
        for (uint32_t j = 0; j < tubeSegments; ++j) {
            const double v = kTwoPi * j / tubeSegments;
            const double radius = ringRadius + tubeRadius * std::cos(v);
            mesh.positions.push_back(Vec3{static_cast<float>(radius * std::cos(u)),
                                          static_cast<float>(tubeRadius * std::sin(v)),
                                          static_cast<float>(-radius * std::sin(u))});
        }
    }

    // Quads are written straight into the corner array (addFace per face would be
    // slower for tens of millions of faces, and the result is the same).
    mesh.faces.resize(count);
    mesh.corners.resize(count * 4);
    const auto index = [tubeSegments](uint32_t i, uint32_t j) { return i * tubeSegments + j; };
    std::size_t face = 0;
    for (uint32_t i = 0; i < ringSegments; ++i) {
        const uint32_t nextI = (i + 1) % ringSegments;
        for (uint32_t j = 0; j < tubeSegments; ++j, ++face) {
            const uint32_t nextJ = (j + 1) % tubeSegments;
            const uint32_t first = static_cast<uint32_t>(face * 4);
            mesh.faces[face] = Face{first, 4};
            mesh.corners[first + 0] = index(i, j);
            mesh.corners[first + 1] = index(nextI, j);
            mesh.corners[first + 2] = index(nextI, nextJ);
            mesh.corners[first + 3] = index(i, nextJ);
        }
    }
    return mesh;
}

TorusSegments torusSegmentsFor(uint64_t triangles) {
    // Square quads: the ring's circumference (2 pi R) and the tube's (2 pi r) are split
    // into segments of the same length, so ring / tube = R / r = 3.
    const double quads = std::max<double>(static_cast<double>((triangles + 1) / 2), 9.0);
    const double ratio = 1.0 / kBenchmarkTubeRatio;
    TorusSegments segments;
    segments.tube = std::max(3u, static_cast<uint32_t>(std::floor(std::sqrt(quads / ratio))));
    segments.ring = std::max(3u, static_cast<uint32_t>(std::ceil(quads / segments.tube)));
    return segments;
}

Mesh makeBenchmarkTorus(uint64_t triangles) {
    const TorusSegments segments = torusSegmentsFor(triangles);
    return makeTorus(segments.ring, segments.tube, 1.0f, kBenchmarkTubeRatio);
}

} // namespace cre
