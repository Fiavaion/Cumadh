// PRD M4 must, in-house half: the validation asset's absolute tangent vector displacement
// map, applied the way Blender Cycles applies one (vdm_reference.h), reproduces the
// high-resolution level within 0.5 % of its bounding-box diagonal. tools/vdm_validate.py
// repeats this in Blender and Arnold themselves.

#include "bake/bake_maps.h"
#include "bake_test_meshes.h"
#include "vdm_reference.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace cumadh;
using namespace cumadh::bake;

TEST_CASE("The validation asset's VDM applied like Cycles reproduces the high level",
          "[bake][vdm][reference]") {
    const uint32_t levels = 3;
    const MultiresMesh mesh = testing::vdmAsset(levels);
    BakeInput input;
    BakeSettings settings;
    std::string error;
    REQUIRE(levelsInput(mesh, 0, levels, input, settings, error));
    settings.width = settings.height = 512;
    settings.padding = 4;
    MapRequest vdm;
    vdm.kind = MapKind::VectorDisplacement;
    settings.maps = {vdm};
    const BakeResult result = bakeMaps(input, settings);
    REQUIRE(result.ok);
    REQUIRE(result.method == Method::Subdivision);

    TargetSurface surface;
    REQUIRE(buildTargetSurface(*input.target, levels, true, surface, error));
    const std::span<const Vec3> high = mesh.level(levels).positions;
    const testing::VdmError applied =
        testing::compareVertices(testing::displaceLikeCycles(surface, result.maps[0].tiles[0]), high);
    const testing::VdmError bare =
        testing::compareVertices(testing::displaceLikeCycles(surface, result.maps[0].tiles[0], 0.0f), high);
    INFO("applied: max " << applied.maxPercent() << " %, rms " << applied.rmsPercent()
                         << " %; undisplaced: max " << bare.maxPercent() << " %");
    CHECK(applied.maxPercent() < 0.5);
    CHECK(applied.rmsPercent() < 0.1);
    // The asset's detail is far beyond the tolerance, so passing means the map carries it.
    CHECK(bare.maxPercent() > 2.0);
}
