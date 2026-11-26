// cumadh_fbx_export_sample <folder>: exports a known scene as FBX with its maps into
// <folder> (sample.fbx, its textures) and writes expected.json, what an importer must
// find: the object, its vertex and polygon counts, positions and UVs per face corner,
// the material and the texture file of each slot. tests/io/blender_fbx_check.py imports
// the file in Blender and compares (ADR-021; PRD M4 "Export OBJ/FBX with maps").

#include "core/json/json.h"
#include "core/material/material.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "io/export/export_scene.h"
#include "io/image/image_io.h"
#include "paint/channel_stack.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

namespace {

using namespace cumadh;

// An n x n grid of quads on z = 0.1 sin(x) cos(y) over [0, 1]^2, UVs (x, y).
Mesh makeGrid(uint32_t n) {
    Mesh mesh;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = static_cast<float>(i) / static_cast<float>(n);
            const float y = static_cast<float>(j) / static_cast<float>(n);
            mesh.positions.push_back({x, y, 0.1f * x * (1.0f - y)});
        }
    }
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t corners[4] = {j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1,
                                         (j + 1) * (n + 1) + i};
            mesh.addFace({corners[0], corners[1], corners[2], corners[3]});
            for (const uint32_t v : corners) {
                mesh.uvs.push_back({mesh.positions[v].x, mesh.positions[v].y});
            }
        }
    }
    return mesh;
}

bool writeTexture(const std::filesystem::path& path) {
    std::string error;
    std::optional<Image> image = Image::create(8, 8, 3, PixelType::UInt8, error, ColorSpace::Srgb);
    return image && io::writeImage(path, *image).empty();
}

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: cumadh_fbx_export_sample <folder>\n");
        return 2;
    }
    const std::filesystem::path folder = argv[1];
    std::error_code ec;
    std::filesystem::create_directories(folder / "sources", ec);

    MultiresMesh mesh(makeGrid(3));
    if (mesh.addLevel().status != AddLevelStatus::Added) {
        std::fprintf(stderr, "cannot add a level\n");
        return 1;
    }
    Scene scene;
    scene.objects.push_back(SceneObject{"Tile", std::move(mesh), true});

    if (!writeTexture(folder / "sources" / "albedo.png") ||
        !writeTexture(folder / "sources" / "normal.png")) {
        std::fprintf(stderr, "cannot write the source textures\n");
        return 1;
    }
    Material material = defaultMaterial();
    material.name = "Clay";
    material.channel(MaterialChannel::Specular).texture = utf8(folder / "sources" / "albedo.png");
    material.channel(MaterialChannel::Normal).texture = utf8(folder / "sources" / "normal.png");
    paint::PaintDocument paint;
    paint::ChannelStack* diffuse = paint.addChannel(paint::PaintChannel::Diffuse, 512);
    const uint32_t layer = diffuse->addLayer("Base");
    diffuse->layer(layer)
        ->texels.obtain(paint::TileKey{1001, 0})
        .store(0, paint::Rgba{1.0f, 0.0f, 0.0f, 1.0f});
    diffuse->recompositeAll();

    io::ExportOptions options;
    options.path = folder / "sample.fbx";
    const io::ExportResult result = io::exportScene(io::ExportInput{&scene, {material}, {&paint}}, options);
    if (!result.ok()) {
        std::fprintf(stderr, "export failed: %s\n", result.error.c_str());
        return 1;
    }

    const Mesh& level = scene.objects[0].mesh.level(1);
    json::Array positions;
    for (const Vec3& p : level.positions) {
        positions.emplace_back(json::Array{double{p.x}, double{p.y}, double{p.z}});
    }
    json::Array uvs;
    for (const Vec2& uv : level.uvs) {
        uvs.emplace_back(json::Array{double{uv.x}, double{uv.y}});
    }
    const json::Value expected = json::Object{
        {"fbx", utf8(options.path)},
        {"object", "Tile"},
        {"vertices", static_cast<double>(level.vertexCount())},
        {"polygons", static_cast<double>(level.faceCount())},
        {"positions", std::move(positions)},
        {"uvs", std::move(uvs)},
        {"material", "Tile_Clay"},
        // Each file, and the Principled BSDF input it must reach where that is fixed.
        {"textures", json::Object{{"sample_Tile_diffuse.1001.png", "Base Color"},
                                  {"normal.png", "Normal"},
                                  {"albedo.png", ""}}},
    };
    std::ofstream out(folder / "expected.json", std::ios::binary);
    out << json::write(expected);
    return out ? 0 : 1;
}
