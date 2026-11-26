// The target surface (src/bake/target_surface.h): "Smooth Target Model" subdivides the
// target as Cumadh's levels do, and "Smooth Target UVs" off keeps the drawn UV layout by
// refining UVs linearly inside each original face (MUDBOX_PARITY §6).

#include "bake/target_surface.h"
#include "bake_test_meshes.h"

#include "core/multires/multires_mesh.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::bake;

namespace {

// Two quads of different widths, with a warped UV layout (not an affine image of the
// positions), so smooth and linear UV refinement differ.
Mesh warpedStrip() {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {3, 0, 0}, {0, 1, 0}, {1, 1, 0}, {3, 1, 0}};
    mesh.addFace({0, 1, 4, 3});
    mesh.addFace({1, 2, 5, 4});
    mesh.uvs = {{0.0f, 0.0f}, {0.5f, 0.1f}, {0.4f, 0.9f}, {0.0f, 1.0f},
                {0.5f, 0.1f}, {1.0f, 0.0f}, {0.9f, 1.0f}, {0.4f, 0.9f}};
    return mesh;
}

} // namespace

TEST_CASE("Linear UV refinement puts each child corner at its coarse feature's UV", "[bake][target]") {
    const Mesh coarse = warpedStrip();
    TargetSurface surface;
    std::string error;
    REQUIRE(buildTargetSurface(coarse, 1, false, surface, error));
    const Mesh& fine = surface.mesh;
    REQUIRE(fine.faceCount() == 8);
    // Each fine corner sits at (or, after smoothing, near) a coarse corner, an edge
    // midpoint or a face centre of the face it came from; its UV must be that feature's
    // linear UV.
    std::size_t checked = 0;
    for (uint32_t f = 0; f < coarse.faceCount(); ++f) {
        const Face face = coarse.faces[f];
        std::vector<Vec3> featurePosition;
        std::vector<Vec2> featureUV;
        Vec3 centre{};
        Vec2 centreUV{};
        for (uint32_t j = 0; j < 4; ++j) {
            const uint32_t a = face.firstCorner + j;
            const uint32_t b = face.firstCorner + (j + 1) % 4;
            featurePosition.push_back(coarse.positions[coarse.corners[a]]);
            featureUV.push_back(coarse.uvs[a]);
            featurePosition.push_back(
                (coarse.positions[coarse.corners[a]] + coarse.positions[coarse.corners[b]]) * 0.5f);
            featureUV.push_back((coarse.uvs[a] + coarse.uvs[b]) * 0.5f);
            centre += coarse.positions[coarse.corners[a]] * 0.25f;
            centreUV = centreUV + coarse.uvs[a] * 0.25f;
        }
        featurePosition.push_back(centre);
        featureUV.push_back(centreUV);
        for (uint32_t j = 0; j < 4; ++j) {
            const Face child = fine.faces[face.firstCorner + j];
            for (uint32_t c = 0; c < 4; ++c) {
                const Vec3 p = fine.positions[fine.corners[child.firstCorner + c]];
                std::size_t nearest = 0;
                for (std::size_t i = 1; i < featurePosition.size(); ++i) {
                    if (length(featurePosition[i] - p) < length(featurePosition[nearest] - p)) {
                        nearest = i;
                    }
                }
                const Vec2 uv = fine.uvs[child.firstCorner + c];
                CHECK(length(uv - featureUV[nearest]) < 1e-6f);
                ++checked;
            }
        }
    }
    CHECK(checked == 32);

    // Smoothed UVs (the default) move the warped layout's inner points.
    TargetSurface smooth;
    REQUIRE(buildTargetSurface(coarse, 1, true, smooth, error));
    float largest = 0.0f;
    for (std::size_t i = 0; i < fine.uvs.size(); ++i) {
        largest = std::max(largest, length(smooth.mesh.uvs[i] - fine.uvs[i]));
    }
    CHECK(largest > 0.01f);
}

TEST_CASE("The smoothed target is the multires level the source sits on", "[bake][target]") {
    MultiresMesh mesh(testing::uvQuadSphere(2));
    mesh.addLevel();
    mesh.addLevel();
    TargetSurface surface;
    std::string error;
    REQUIRE(buildTargetSurface(mesh.base(), 2, true, surface, error));
    // No detail was sculpted, so level 2 is exactly the target subdivided twice.
    CHECK(surface.mesh.positions == mesh.level(2).positions);
    CHECK(surface.mesh.corners == mesh.level(2).corners);
    CHECK(surface.mesh.uvs == mesh.level(2).uvs);
    CHECK(surface.triangles.count() == 2 * mesh.level(2).faceCount());
    Mesh noUVs = mesh.base();
    noUVs.uvs.clear();
    CHECK_FALSE(buildTargetSurface(noUVs, 1, true, surface, error));
    CHECK_FALSE(error.empty());
}
