// cre_vdm_assets: writes the vector displacement validation assets (PRD M4 must, "golden
// assets in tests/assets/vdm/"; MUDBOX_PARITY §6) into a folder, for tools/vdm_validate.py:
//
//   low.obj             the target: tests/bake's UV quad sphere (level 0), with UVs
//   high.obj            the reference: the asset's top level (vdmAsset)
//   vdm.pfm             absolute tangent vector displacement, Subdivision method
//   normal.pfm          tangent space normal map, ray cast like Blender's
//                       selected-to-active bake (FurthestOutside from the cage)
//   normal_coverage.pfm the normal map's coverage: 1 surface, 0.5 padding, 0 empty
//   assets.json         the settings the validator must use, and the in-house reference
//                       applier's result (vdm_reference.h)
//
// Images are PFM (32-bit float, little endian, rows bottom to top), because writing EXR
// belongs to the io layer (OpenImageIO), which this slice does not have yet.
//
// Usage: cre_vdm_assets <folder> [levels=4] [size=1024]

#include "bake/bake_maps.h"
#include "bake_test_meshes.h"
#include "io/obj.h"
#include "vdm_reference.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace cre;
using namespace cre::bake;

namespace {

bool writePfm(const std::filesystem::path& path, const BakeImage& image) {
    std::ofstream out(path, std::ios::binary);
    out << (image.channels == 3 ? "PF" : "Pf") << "\n" << image.width << " " << image.height << "\n-1.0\n";
    for (uint32_t row = 0; row < image.height; ++row) {
        const float* first = image.texel(0, image.height - 1 - row); // PFM stores the bottom row first
        out.write(reinterpret_cast<const char*>(first),
                  std::streamsize(sizeof(float)) * image.width * image.channels);
    }
    return bool(out);
}

bool writeCoverage(const std::filesystem::path& path, const BakeImage& image) {
    BakeImage coverage(image.tile, image.width, image.height, 1);
    for (std::size_t i = 0; i < image.coverage.size(); ++i) {
        coverage.pixels[i] = image.coverage[i] == Coverage::Surface   ? 1.0f
                             : image.coverage[i] == Coverage::Padding ? 0.5f
                                                                      : 0.0f;
    }
    return writePfm(path, coverage);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: cre_vdm_assets <folder> [levels=4] [size=1024]\n";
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
    if (!writePfm(folder / "vdm.pfm", vdmResult.maps[0].tiles[0]) ||
        !writePfm(folder / "normal.pfm", normalResult.maps[0].tiles[0]) ||
        !writeCoverage(folder / "normal_coverage.pfm", normalResult.maps[0].tiles[0])) {
        std::cerr << "could not write the images\n";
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
