// The remesh of the tutorial head (fix request C-002, docs/fix-requests.md): with the Remesh
// dialog's defaults, the head's two eye sockets, mirror images of each other, come through
// alike and without a crease, and nothing folds over itself. assets/tutorial/tutorial_head.obj is
// makeTestHead(16) (tools/gen_tutorial_scene.py).

#include "core/mesh/normals.h"
#include "core/mesh/primitives.h"
#include "remesh/remesh.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <span>
#include <utility>
#include <vector>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

// The eye sockets' centres on the head (primitives.cpp, gen_tutorial_scene.py): longitude
// +-0.42 about +Y (0 facing +Z), latitude 0.2.
constexpr float kEyeLongitude = 0.42f;
constexpr float kEyeLatitude = 0.2f;

Vec3 eyeDirection(float side) {
    const float lon = side * kEyeLongitude;
    return {std::sin(lon) * std::cos(kEyeLatitude), std::sin(kEyeLatitude),
            std::cos(lon) * std::cos(kEyeLatitude)};
}

// Edges whose two faces meet at more than 90 degrees: the mesh folds over itself there.
std::size_t foldedEdges(const Mesh& mesh) {
    std::map<std::pair<uint32_t, uint32_t>, std::vector<uint32_t>> facesOf;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t i = 0; i < v.size(); ++i) {
            const uint32_t a = v[i];
            const uint32_t b = v[(i + 1) % v.size()];
            facesOf[{std::min(a, b), std::max(a, b)}].push_back(f);
        }
    }
    std::size_t folded = 0;
    for (const auto& [edge, faces] : facesOf) {
        if (faces.size() == 2 && dot(polygonNormalTimesTwoArea(mesh, faces[0]),
                                     polygonNormalTimesTwoArea(mesh, faces[1])) < 0.0f) {
            ++folded;
        }
    }
    return folded;
}

// The largest angle, in degrees, between the normals of two faces sharing a vertex, over the
// vertices whose direction from the centre (the head's 1.2 stretch in y undone) lies within
// `radius` radians of `centre`: a crease or fold shows as a large angle.
double largestFold(const Mesh& mesh, Vec3 centre, float radius) {
    std::vector<Vec3> faceNormal(mesh.faceCount());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const Vec3 n = polygonNormalTimesTwoArea(mesh, f);
        const float l = length(n);
        faceNormal[f] = l > 0.0f ? n / l : Vec3{};
    }
    std::vector<std::vector<uint32_t>> facesOf(mesh.vertexCount());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        for (const uint32_t v : mesh.faceVertices(f)) {
            facesOf[v].push_back(f);
        }
    }
    const float cosRadius = std::cos(radius);
    double worst = 0.0;
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        Vec3 d = mesh.positions[v];
        d.y /= 1.2f;
        const float l = length(d);
        if (!(l > 0.0f) || dot(d / l, centre) < cosRadius) {
            continue;
        }
        const std::vector<uint32_t>& around = facesOf[v];
        for (std::size_t i = 0; i < around.size(); ++i) {
            for (std::size_t j = i + 1; j < around.size(); ++j) {
                const float c = std::clamp(dot(faceNormal[around[i]], faceNormal[around[j]]), -1.0f, 1.0f);
                worst = std::max(worst, static_cast<double>(std::acos(c)) * 57.29577951308232);
            }
        }
    }
    return worst;
}

} // namespace

TEST_CASE("The tutorial head's eye sockets remesh alike and without a crease", "[remesh][C-002]") {
    RemeshSource source;
    source.surface = makeTestHead(16);
    const RemeshOptions options; // the Remesh dialog's defaults
    const RemeshResult result = remeshSurface(source, options, {}, {});
    INFO(result.error);
    REQUIRE(result.ok);
    const Mesh& top = result.mesh->level(result.mesh->highestLevel());

    // Before the fix (QuadriFlow on the head's 1 536 flat quads): 27.6 and 25.0 degrees, the
    // source's own 28-degree facets copied, unevenly; after: about 9.3 and 9.9.
    const double plusX = largestFold(top, eyeDirection(1.0f), 0.3f);
    const double minusX = largestFold(top, eyeDirection(-1.0f), 0.3f);
    INFO("largest fold: +x socket " << plusX << " deg, -x socket " << minusX << " deg");
    CHECK(result.report.smoothingSteps == 2);
    CHECK(plusX < 15.0);
    CHECK(minusX < 15.0);
    CHECK(std::abs(plusX - minusX) < 3.0);
    // No knot of faces folded over each other anywhere (before: a knot of them beside the nose).
    CHECK(foldedEdges(top) == 0);
}

// Where QuadriFlow leaves a knot depends on the target and on the platform (CI's macOS run
// left 12 folded edges at the default target that Windows and Linux did not). These two
// targets left a fold on Windows before the untangling took faces meeting at more than 90
// degrees and relaxed longer: at 19 000 a pleat of 20 folded edges, at 30 000 four.
TEST_CASE("The tutorial head remeshes without a fold at targets that used to leave one", "[remesh]") {
    for (const uint32_t target : {19000u, 30000u}) {
        INFO("target " << target);
        RemeshSource source;
        source.surface = makeTestHead(16);
        RemeshOptions options;
        options.targetFaces = target;
        const RemeshResult result = remeshSurface(source, options, {}, {});
        INFO(result.error);
        REQUIRE(result.ok);
        // The target still leaves QuadriFlow a fold to deal with: the untangling opened one,
        // or a seed retry was needed (since 2026-12-04 a retry can also correct the count,
        // and the attempt kept may be one that never folded). Checked on Windows only, where
        // these targets were measured: on macOS (2026-12-09, AppleClang 21) target 19 000
        // gives QuadriFlow no fold at all, so there is nothing to untangle.
#ifdef _WIN32
        CHECK((result.report.untangledVertices > 0 || result.report.seedRetries > 0));
#endif
        CHECK(foldedEdges(result.mesh->level(result.mesh->highestLevel())) == 0);
    }
}
