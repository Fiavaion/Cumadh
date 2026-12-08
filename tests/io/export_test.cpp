// Export with maps (io/export; PRD M4 "Export OBJ/FBX with maps; export layer stack
// flattened or per layer"; MUDBOX_PARITY §12).

#include "io/export/export_scene.h"
#include "io/export/fbx_export.h"
#include "io/export/obj_export.h"
#include "io/fbx.h"
#include "io/image/image_io.h"
#include "io/obj.h"
#include "io/project_test_support.h"
#include "io/temp_file.h"
#include "paint/paint_persistence.h"

#include <catch2/catch_test_macros.hpp>

#include <ufbx.h>

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>

namespace cumadh {
namespace {

using namespace project_test;

// A folder removed with everything in it when the test ends.
class TempFolder {
  public:
    TempFolder() : m_path(test::uniqueTempPath("cumadh_export", "")) {
        std::filesystem::create_directories(m_path);
    }
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    const std::filesystem::path& path() const { return m_path; }

  private:
    std::filesystem::path m_path;
};

std::string readText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// The MTL's "key value" lines of each material.
std::map<std::string, std::map<std::string, std::string>> parseMtl(const std::string& text) {
    std::map<std::string, std::map<std::string, std::string>> out;
    std::istringstream lines(text);
    std::string line;
    std::string current;
    while (std::getline(lines, line)) {
        const std::size_t space = line.find(' ');
        if (line.empty() || line[0] == '#' || space == std::string::npos) {
            continue;
        }
        const std::string key = line.substr(0, space);
        const std::string value = line.substr(space + 1);
        if (key == "newmtl") {
            current = value;
        } else {
            out[current][key] = value;
        }
    }
    return out;
}

void writePng(const std::filesystem::path& path) {
    std::string error;
    Image image = *Image::create(8, 8, 3, PixelType::UInt8, error, ColorSpace::Srgb);
    REQUIRE(io::writeImage(path, image).empty());
}

// A UV-mapped plane at level 1 with a sculpt layer, a material naming a diffuse file and
// a normal UDIM set, and diffuse paint on tiles 1001 and 1002.
struct Fixture {
    TempFolder sources;
    TempFolder out;
    Scene scene;
    std::vector<std::optional<Material>> materials;
    std::unique_ptr<paint::PaintDocument> paint = std::make_unique<paint::PaintDocument>();
    uint32_t layer = 0;

    Fixture() {
        MultiresMesh mesh(paint::test::makePlane(4));
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
        sculpt(mesh, 1, kBaseDetail, 5, 2);
        layer = addLayer(mesh, 1, "Fine detail");
        sculpt(mesh, 1, layer, 6, 3);
        auto opacity = LayerPropertyCommand::opacity(mesh, 1, layer, 0.5f);
        REQUIRE(opacity->redo());
        scene.objects.push_back(SceneObject{"Tile", std::move(mesh), true});
        scene.objects.push_back(SceneObject{"Hidden", MultiresMesh(paint::test::makePlane(1)), false});

        writePng(sources.path() / "albedo.png");
        writePng(sources.path() / "bumps.1001.png");
        writePng(sources.path() / "bumps.1002.png");
        Material material = defaultMaterial();
        material.name = "Clay";
        material.channel(MaterialChannel::Diffuse).value = Vec3{0.25f, 0.5f, 0.75f};
        const auto text = [](const std::filesystem::path& p) {
            const std::u8string u = p.u8string();
            return std::string(u.begin(), u.end());
        };
        material.channel(MaterialChannel::Specular).texture = text(sources.path() / "albedo.png");
        material.channel(MaterialChannel::Normal).texture = text(sources.path() / "bumps.<UDIM>.png");
        materials = {material, std::nullopt};

        paint::ChannelStack* diffuse = paint->addChannel(paint::PaintChannel::Diffuse, 512);
        const uint32_t a = diffuse->addLayer("Base");
        const uint32_t b = diffuse->addLayer("Spots");
        diffuse->layer(a)
            ->texels.obtain(paint::TileKey{1001, 0})
            .store(3, paint::Rgba{1.0f, 0.5f, 0.25f, 1.0f});
        diffuse->layer(b)
            ->texels.obtain(paint::TileKey{1002, 5})
            .store(9, paint::Rgba{0.2f, 0.4f, 0.6f, 0.5f});
        diffuse->recompositeAll();
    }

    io::ExportResult run(const std::string& file, io::LayerExport sculpt, io::LayerExport paintLayers,
                         std::optional<float> decimate = std::nullopt) {
        io::ExportOptions options;
        options.path = out.path() / file;
        options.sculptLayers = sculpt;
        options.paintLayers = paintLayers;
        options.decimateRatio = decimate;
        return io::exportScene(io::ExportInput{&scene, materials, {paint.get(), nullptr}}, options);
    }
};

} // namespace

TEST_CASE("OBJ export writes the shown level, its UVs and an MTL naming every map", "[io][export]") {
    Fixture fixture;
    const io::ExportResult result =
        fixture.run("tile.obj", io::LayerExport::Flattened, io::LayerExport::Flattened);
    INFO(result.error);
    REQUIRE(result.ok());
    const std::filesystem::path obj = fixture.out.path() / "tile.obj";
    REQUIRE(result.files.front() == obj);

    // The visible object only, at its active level, positions and UVs bit for bit.
    const io::ObjReadResult read = io::loadObjFile(obj);
    REQUIRE(read.ok());
    const Mesh& level = fixture.scene.objects[0].mesh.level(1);
    CHECK(sameBits(read.mesh.positions, level.positions));
    CHECK(sameBits(read.mesh.uvs, level.uvs));
    CHECK(read.mesh.corners == level.corners);
    CHECK(readText(obj).find("mtllib tile.mtl") != std::string::npos);
    CHECK(readText(obj).find("usemtl Tile_Clay") != std::string::npos);

    const auto mtl = parseMtl(readText(fixture.out.path() / "tile.mtl"));
    REQUIRE(mtl.count("Tile_Clay"));
    const auto& clay = mtl.at("Tile_Clay");
    CHECK(clay.at("Kd") == "0.25 0.5 0.75");
    // The paint composite overrides nothing the material had for diffuse; specular and the
    // normal set are copied beside the OBJ, the set named by its pattern.
    CHECK(clay.at("map_Kd") == "tile_Tile_diffuse.<UDIM>.png");
    CHECK(clay.at("map_Ks") == "albedo.png");
    CHECK(clay.at("norm") == "bumps.<UDIM>.png");
    CHECK(clay.at("map_Bump") == "bumps.<UDIM>.png");
    for (const char* file : {"albedo.png", "bumps.1001.png", "bumps.1002.png", "tile_Tile_diffuse.1001.png",
                             "tile_Tile_diffuse.1002.png"}) {
        INFO(file);
        CHECK(std::filesystem::exists(fixture.out.path() / file));
    }
    CHECK_FALSE(std::filesystem::exists(fixture.out.path() / "tile_Tile_Fine_detail.obj"));
}

TEST_CASE("two textures with one file name are both copied, the second under another name", "[io][export]") {
    Fixture fixture;
    const std::filesystem::path other = fixture.sources.path() / "other";
    std::filesystem::create_directories(other);
    { // not the first albedo.png's bytes
        std::string error;
        Image image = *Image::create(16, 16, 3, PixelType::UInt8, error, ColorSpace::Srgb);
        REQUIRE(io::writeImage(other / "albedo.png", image).empty());
    }
    const std::u8string u = (other / "albedo.png").u8string();
    fixture.materials[0]->channel(MaterialChannel::Normal).texture = std::string(u.begin(), u.end());
    const io::ExportResult result =
        fixture.run("tile.obj", io::LayerExport::Flattened, io::LayerExport::Flattened);
    INFO(result.error);
    REQUIRE(result.ok());
    const auto mtl = parseMtl(readText(fixture.out.path() / "tile.mtl"));
    const auto& clay = mtl.at("Tile_Clay");
    CHECK(clay.at("map_Ks") == "albedo.png");
    CHECK(clay.at("norm") == "albedo_2.png");
    const auto size = [&](const char* name) { return std::filesystem::file_size(fixture.out.path() / name); };
    CHECK(size("albedo.png") == std::filesystem::file_size(fixture.sources.path() / "albedo.png"));
    CHECK(size("albedo_2.png") == std::filesystem::file_size(other / "albedo.png"));
    CHECK(size("albedo.png") != size("albedo_2.png"));

    // The same file named by two channels is one copy.
    fixture.materials[0]->channel(MaterialChannel::Normal).texture =
        fixture.materials[0]->channel(MaterialChannel::Specular).texture;
    REQUIRE(fixture.run("again.obj", io::LayerExport::Flattened, io::LayerExport::Flattened).ok());
    CHECK(parseMtl(readText(fixture.out.path() / "again.mtl")).at("Tile_Clay").at("norm") == "albedo.png");
}

TEST_CASE("a texture path that names no image is not copied beside the export", "[io][export]") {
    // A crafted project's material.json could name any file (release gate 2026-12-08).
    Fixture fixture;
    const std::filesystem::path secret = fixture.sources.path() / "letter.docx";
    {
        std::ofstream file(secret, std::ios::binary);
        file << "not a texture";
    }
    const std::u8string u = secret.u8string();
    fixture.materials[0]->channel(MaterialChannel::Normal).texture = std::string(u.begin(), u.end());
    const io::ExportResult result =
        fixture.run("tile.obj", io::LayerExport::Flattened, io::LayerExport::Flattened);
    INFO(result.error);
    REQUIRE(result.ok());
    CHECK_FALSE(std::filesystem::exists(fixture.out.path() / "letter.docx"));
    CHECK(std::any_of(result.notes.begin(), result.notes.end(), [](const std::string& note) {
        return note.find("letter.docx is not an image file") != std::string::npos;
    }));
    const auto mtl = parseMtl(readText(fixture.out.path() / "tile.mtl"));
    const auto& clay = mtl.at("Tile_Clay");
    CHECK(clay.count("norm") == 0);
    CHECK(clay.at("map_Ks") == "albedo.png"); // the real image is still copied
}

TEST_CASE("exported paint is the composite bit for bit, and each layer when asked", "[io][export]") {
    Fixture fixture;
    const io::ExportResult result =
        fixture.run("tile.obj", io::LayerExport::Flattened, io::LayerExport::PerLayer);
    REQUIRE(result.ok());
    const paint::ChannelStack& stack = *fixture.paint->channel(paint::PaintChannel::Diffuse);
    paint::PaintLayer composite{0,
                                "",
                                1.0f,
                                true,
                                false,
                                paint::BlendMode::Normal,
                                paint::TiledTexture(stack.format(), stack.side())};
    for (const paint::TileKey key : stack.composite().keys()) {
        composite.texels.put(key, stack.composite().find(key));
    }
    std::string error;
    const auto expected = paint::layerToImages(stack, composite, error);
    REQUIRE(expected);
    REQUIRE(expected->size() == 2);
    for (const paint::UdimImage& image : *expected) {
        const io::ImageReadResult read =
            io::readImage(fixture.out.path() / ("tile_Tile_diffuse." + std::to_string(image.udim) + ".png"));
        REQUIRE(read.ok());
        CHECK(read.image == image.image);
    }
    const auto spots = paint::layerToImages(stack, stack.layers()[1], error);
    REQUIRE(spots);
    const io::ImageReadResult read = io::readImage(fixture.out.path() / "tile_Tile_diffuse_Spots.1002.png");
    REQUIRE(read.ok());
    CHECK(read.image == spots->front().image);
    CHECK(std::filesystem::exists(fixture.out.path() / "tile_Tile_diffuse_Base.1001.png"));
}

TEST_CASE("sculpt layers export flattened, or per layer as one mesh file each", "[io][export]") {
    Fixture fixture;
    const io::ExportResult result =
        fixture.run("tile.obj", io::LayerExport::PerLayer, io::LayerExport::Flattened);
    REQUIRE(result.ok());
    const MultiresMesh& mesh = fixture.scene.objects[0].mesh;
    const io::ObjReadResult layerFile = io::loadObjFile(fixture.out.path() / "tile_Tile_Fine_detail.obj");
    REQUIRE(layerFile.ok());
    const std::vector<Vec3> expected = io::levelPositionsWithLayer(mesh, 1, fixture.layer);
    CHECK(sameBits(layerFile.mesh.positions, expected));
    // With the level's only layer, visible, that is the level as shown, bit for bit.
    CHECK(sameBits(expected, mesh.level(1).positions));
    // Without any layer it is not.
    const std::vector<Vec3> bare = io::levelPositionsWithLayer(mesh, 1, kBaseDetail);
    CHECK_FALSE(sameBits(bare, expected));
}

TEST_CASE("export can write a decimated copy, per-layer files on the same triangles, the scene unchanged",
          "[io][export][decimate]") {
    // PRD M5 "Decimation (quadric) for export" (remesh/decimate.h).
    Fixture fixture;
    const MultiresMesh& mesh = fixture.scene.objects[0].mesh;
    const std::vector<Vec3> before = mesh.level(1).positions;
    const io::ExportResult result =
        fixture.run("tile.obj", io::LayerExport::PerLayer, io::LayerExport::Flattened, 0.25f);
    INFO(result.error);
    REQUIRE(result.ok());
    CHECK(std::any_of(result.notes.begin(), result.notes.end(),
                      [](const std::string& note) { return note.find("decimated") != std::string::npos; }));

    const io::ObjReadResult read = io::loadObjFile(fixture.out.path() / "tile.obj");
    REQUIRE(read.ok());
    const uint64_t triangles = 2 * mesh.level(1).faceCount(); // the level's quads
    CHECK(read.mesh.faceCount() <= triangles / 4);
    CHECK(read.mesh.faceCount() > 0);
    for (const Face& face : read.mesh.faces) {
        CHECK(face.cornerCount == 3);
    }
    CHECK(read.mesh.uvs.size() == read.mesh.corners.size());
    // Every written vertex is one of the level's, as shown.
    const auto isOneOf = [](Vec3 p, const std::vector<Vec3>& points) {
        return std::any_of(points.begin(), points.end(),
                           [p](Vec3 q) { return p.x == q.x && p.y == q.y && p.z == q.z; });
    };
    for (const Vec3 p : read.mesh.positions) {
        CHECK(isOneOf(p, mesh.level(1).positions));
    }
    // The layer's file has the same triangles, at that layer's positions.
    const io::ObjReadResult layer = io::loadObjFile(fixture.out.path() / "tile_Tile_Fine_detail.obj");
    REQUIRE(layer.ok());
    CHECK(layer.mesh.corners == read.mesh.corners);
    const std::vector<Vec3> layerPositions = io::levelPositionsWithLayer(mesh, 1, fixture.layer);
    for (const Vec3 p : layer.mesh.positions) {
        CHECK(isOneOf(p, layerPositions));
    }
    // The scene is not changed.
    CHECK(mesh.level(1).faceCount() * 2 == triangles);
    CHECK(sameBits(mesh.level(1).positions, before));
}

TEST_CASE("export refuses a level waiting to be re-smoothed and a scene with nothing visible",
          "[io][export]") {
    Fixture fixture;
    MultiresMesh& mesh = fixture.scene.objects[0].mesh;
    REQUIRE(mesh.setActiveLevel(0));
    sculpt(mesh, 0, kBaseDetail, 8, 5);
    io::ExportOptions options;
    options.path = fixture.out.path() / "stale.obj";
    options.level = 1;
    const io::ExportResult stale =
        io::exportScene(io::ExportInput{&fixture.scene, fixture.materials, {}}, options);
    CHECK_FALSE(stale.ok());
    CHECK(stale.error.find("waiting") != std::string::npos);
    CHECK_FALSE(std::filesystem::exists(options.path));

    fixture.scene.objects[0].visible = false;
    options.level.reset();
    const io::ExportResult none = io::exportScene(io::ExportInput{&fixture.scene, {}, {}}, options);
    CHECK_FALSE(none.ok());
}

TEST_CASE("FBX export reads back through ufbx: counts, UVs, material and texture paths", "[io][export]") {
    Fixture fixture;
    const io::ExportResult result =
        fixture.run("tile.fbx", io::LayerExport::Flattened, io::LayerExport::Flattened);
    INFO(result.error);
    REQUIRE(result.ok());
    const std::filesystem::path fbx = fixture.out.path() / "tile.fbx";

    // Cumadh's own reader (ufbx inside) gives the same mesh back.
    const io::SceneReadResult read = io::loadFbxFile(fbx);
    REQUIRE(read.ok());
    REQUIRE(read.scene.objects.size() == 1);
    CHECK(read.scene.objects[0].name == "Tile");
    const Mesh& level = fixture.scene.objects[0].mesh.level(1);
    const Mesh& back = read.scene.objects[0].mesh.base();
    CHECK(sameBits(back.positions, level.positions));
    CHECK(sameBits(back.uvs, level.uvs));
    CHECK(back.corners == level.corners);

    // The material and its textures, through ufbx directly.
    ufbx_error error{};
    const std::u8string name = fbx.u8string();
    ufbx_scene* scene =
        ufbx_load_file_len(reinterpret_cast<const char*>(name.data()), name.size(), nullptr, &error);
    REQUIRE(scene != nullptr);
    REQUIRE(scene->materials.count == 1);
    const ufbx_material* material = scene->materials.data[0];
    CHECK(std::string(material->name.data, material->name.length) == "Tile_Clay");
    CHECK(material->fbx.diffuse_color.value_vec3.y == 0.5);
    const auto relative = [](const ufbx_material_map& map) {
        return map.texture == nullptr
                   ? std::string("(none)")
                   : std::string(map.texture->relative_filename.data, map.texture->relative_filename.length);
    };
    CHECK(relative(material->fbx.diffuse_color) == "tile_Tile_diffuse.<UDIM>.png");
    CHECK(relative(material->fbx.specular_color) == "albedo.png");
    CHECK(relative(material->fbx.normal_map) == "bumps.<UDIM>.png");
    REQUIRE(material->fbx.specular_color.texture != nullptr);
    const ufbx_string absolute = material->fbx.specular_color.texture->absolute_filename;
    CHECK(std::filesystem::path(std::string(absolute.data, absolute.length)) ==
          std::filesystem::path(fixture.out.path() / "albedo.png").generic_string());
    REQUIRE(scene->meshes.count == 1);
    CHECK(scene->meshes.data[0]->num_faces == level.faceCount());
    CHECK(scene->meshes.data[0]->num_vertices == level.vertexCount());
    ufbx_free_scene(scene);
}

TEST_CASE("map references are relative inside the export folder, absolute outside it", "[io][export]") {
    const std::filesystem::path folder = std::filesystem::path("C:/out/models");
    CHECK(io::mapReference(folder / "maps" / "skin.png", folder) == "maps/skin.png");
    CHECK(io::mapReference(std::filesystem::path("C:/out/skin.png"), folder) == "C:/out/skin.png");
    CHECK(io::fileNamePart("Head 2/left:ear") == "Head_2_left_ear");
    CHECK(io::fileNamePart("Créatúr") == "Créatúr");
}

} // namespace cumadh
