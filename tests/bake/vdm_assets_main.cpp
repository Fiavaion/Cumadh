// cumadh_vdm_assets: writes the vector displacement validation assets (PRD M4 must, "golden
// assets in tests/assets/vdm/"; MUDBOX_PARITY §6) into a folder, for tools/vdm_validate.py:
//
//   low.obj             the target: tests/bake's UV quad sphere (level 0), with UVs
//   high.obj            the reference: the asset's top level (vdmAsset)
//   vdm.<UDIM>.exr      absolute tangent vector displacement, Subdivision method
//   normal.<UDIM>.exr   tangent space normal map, ray cast like Blender's
//                       selected-to-active bake (FurthestOutside from the cage)
//   normal_coverage.<UDIM>.exr  the normal map's coverage: 1 surface, 0.5 padding, 0 empty
//   assets.json         the settings the validator must use, and the in-house reference
//                       applier's result (vdm_reference.h)
//
// Images are 32-bit float EXR, one file per UDIM tile named by io/image/udim.h (the UV
// sphere uses tile 1001 only), written by io/image (ADR-015) as the bake holds them.
//
// Usage: cumadh_vdm_assets <folder> [levels=4] [size=1024]

#include "bake/bake_maps.h"
#include "bake_test_meshes.h"
#include "io/image/image_io.h"
#include "io/image/udim.h"
#include "io/obj.h"
#include "vdm_reference.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::bake;

namespace {

// Writes every tile of `map` to the tile set `pattern` (a "<UDIM>" file name).
bool writeTiles(const std::filesystem::path& pattern, const BakedMap& map, std::string& error) {
    for (const BakedTile& tile : map.tiles) {
        error = io::writeImage(io::udimTilePath(pattern, tile.tile.number()), tile.image);
        if (!error.empty()) {
            return false;
        }
    }
    return true;
}

// The coverage of every tile of `map` as one-channel float images: 1 surface, 0.5
// padding, 0 empty.
bool writeCoverage(const std::filesystem::path& pattern, const BakedMap& map, std::string& error) {
    for (const BakedTile& tile : map.tiles) {
        std::optional<Image> coverage =
            Image::create(int(tile.width()), int(tile.height()), 1, PixelType::Float32, error);
        if (!coverage) {
            return false;
        }
        std::vector<float>& values = *coverage->floatSamples();
        for (std::size_t i = 0; i < tile.coverage.size(); ++i) {
            values[i] = tile.coverage[i] == Coverage::Surface   ? 1.0f
                        : tile.coverage[i] == Coverage::Padding ? 0.5f
                                                                : 0.0f;
        }
        error = io::writeImage(io::udimTilePath(pattern, tile.tile.number()), *coverage);
        if (!error.empty()) {
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: cumadh_vdm_assets <folder> [levels=4] [size=1024]\n";
        return 2;
    }
    const std::filesystem::path folder = argv[1];
    const uint32_t levels = argc > 2 ? uint32_t(std::atoi(argv[2])) : 4;
    const uint32_t size = argc > 3 ? uint32_t(std::atoi(argv[3])) : 1024;
    const float cage = 0.2f; // normal map: the ray casting cage, beyond the asset's detail
    std::filesystem::create_directories(folder);

    const MultiresMesh mesh = testing::vdmAsset(levels);
    std::string error;
    if (!io::saveObjFile(folder / "low.obj", mesh.base(), error) ||
        !io::saveObjFile(folder / "high.obj", mesh.level(levels), error)) {
        std::cerr << error << "\n";
        return 1;
    }

    BakeInput input;
    BakeSettings settings;
    if (!levelsInput(mesh, 0, levels, input, settings, error)) {
        std::cerr << error << "\n";
        return 1;
    }
    settings.width = settings.height = size;
    settings.padding = 8;
    MapRequest vdm;
    vdm.kind = MapKind::VectorDisplacement;
    settings.maps = {vdm};
    const BakeResult vdmResult = bakeMaps(input, settings);

    BakeSettings normalSettings = settings;
    normalSettings.method = Method::RayCasting;
    normalSettings.choice = SampleChoice::FurthestOutside;
    normalSettings.searchDistance = cage;
    MapRequest normalMap;
    normalMap.kind = MapKind::TangentNormal;
    normalSettings.maps = {normalMap};
    const BakeResult normalResult = bakeMaps(input, normalSettings);
    if (!vdmResult.ok || !normalResult.ok) {
        std::cerr << vdmResult.error << normalResult.error << "\n";
        return 1;
    }
    if (!writeTiles(folder / "vdm.<UDIM>.exr", vdmResult.maps[0], error) ||
        !writeTiles(folder / "normal.<UDIM>.exr", normalResult.maps[0], error) ||
        !writeCoverage(folder / "normal_coverage.<UDIM>.exr", normalResult.maps[0], error)) {
        std::cerr << error << "\n";
        return 1;
    }

    TargetSurface surface;
    if (!buildTargetSurface(*input.target, levels, true, surface, error)) {
        std::cerr << error << "\n";
        return 1;
    }
    const std::span<const Vec3> high = mesh.level(levels).positions;
    const testing::VdmError applied =
        testing::compareVertices(testing::displaceLikeCycles(surface, vdmResult.maps[0].tiles[0]), high);
    const testing::VdmError bare = testing::compareVertices(
        testing::displaceLikeCycles(surface, vdmResult.maps[0].tiles[0], 0.0f), high);

    std::ofstream json(folder / "assets.json");
    json << "{\n  \"levels\": " << levels << ",\n  \"size\": " << size << ",\n  \"cage\": " << cage
         << ",\n  \"normal_misses\": " << normalResult.misses
         << ",\n  \"normal_samples\": " << normalResult.samples
         << ",\n  \"reference_applier\": {\"max_percent\": " << applied.maxPercent()
         << ", \"rms_percent\": " << applied.rmsPercent()
         << ", \"undisplaced_max_percent\": " << bare.maxPercent() << "}\n}\n";
    std::cout << "assets written to " << folder.string() << "\nreference applier (Cycles formula): max "
              << applied.maxPercent() << " %, rms " << applied.rmsPercent()
              << " % of the diagonal (undisplaced " << bare.maxPercent() << " %)\n";
    return json ? 0 : 1;
}
