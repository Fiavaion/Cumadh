#include "io/export/export_scene.h"

#include "io/export/fbx_export.h"
#include "io/export/obj_export.h"
#include "io/file_util.h"
#include "io/image/image_io.h"
#include "io/image/udim.h"
#include "paint/paint_persistence.h"
#include "remesh/decimate.h"

#include <algorithm>
#include <cctype>
#include <deque>
#include <map>
#include <string>
#include <system_error>

namespace cumadh::io {

namespace {

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path fromUtf8(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

MapSlot slotOf(MaterialChannel channel) {
    switch (channel) {
    case MaterialChannel::Diffuse: return MapSlot::Diffuse;
    case MaterialChannel::Specular: return MapSlot::Specular;
    case MaterialChannel::Gloss: return MapSlot::Gloss;
    case MaterialChannel::Bump: return MapSlot::Bump;
    case MaterialChannel::Normal: return MapSlot::Normal;
    case MaterialChannel::Reflection: return MapSlot::Reflection;
    case MaterialChannel::Emissive: return MapSlot::Emissive;
    }
    return MapSlot::Diffuse;
}

std::optional<MapSlot> slotOf(paint::PaintChannel channel) {
    using paint::PaintChannel;
    switch (channel) {
    case PaintChannel::Diffuse: return MapSlot::Diffuse;
    case PaintChannel::Specular: return MapSlot::Specular;
    case PaintChannel::Gloss: return MapSlot::Gloss;
    case PaintChannel::Bump: return MapSlot::Bump;
    case PaintChannel::Normal: return MapSlot::Normal;
    case PaintChannel::Reflection: return MapSlot::Reflection;
    case PaintChannel::Emissive: return MapSlot::Emissive;
    case PaintChannel::Opacity: return MapSlot::Opacity;
    case PaintChannel::Incandescence: return std::nullopt;
    }
    return std::nullopt;
}

void setMap(ExportMaterial& material, MapSlot slot, std::filesystem::path file) {
    const auto it = std::find_if(material.maps.begin(), material.maps.end(),
                                 [slot](const auto& map) { return map.first == slot; });
    if (it != material.maps.end()) {
        it->second = std::move(file);
    } else {
        material.maps.emplace_back(slot, std::move(file));
    }
}

// Whether `path` names an image a material can use: the formats Cumadh reads and the other
// common texture formats an imported FBX can reference.
bool isTextureFile(const std::filesystem::path& path) {
    if (isImageFileExtension(path)) {
        return true;
    }
    std::string extension = utf8(path.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* known : {".tga", ".bmp", ".hdr", ".dds", ".psd", ".tx", ".webp"}) {
        if (extension == known) {
            return true;
        }
    }
    return false;
}

class Exporter {
  public:
    Exporter(const ExportOptions& options, ExportResult& result)
        : m_options(options), m_result(result), m_folder(options.path.parent_path()),
          m_stem(utf8(options.path.stem())) {}

    // A material texture: copied beside the export (with every tile of a set), or kept.
    bool texture(const std::string& texture, ExportMaterial& material, MapSlot slot) {
        const std::filesystem::path source = fromUtf8(texture);
        if (!m_options.copyTextures) {
            setMap(material, slot, source);
            return true;
        }
        // The path comes from the project (material.json): only images are copied, so a crafted
        // project cannot have any other file copied beside the export (release gate 2026-12-08).
        if (!isTextureFile(source)) {
            m_result.notes.push_back("the texture " + texture + " is not an image file and is left out");
            return true;
        }
        std::vector<std::filesystem::path> files;
        if (isUdimPattern(source)) {
            std::string error;
            const std::optional<std::vector<UdimTileFile>> tiles = findUdimTiles(source, error);
            if (!tiles || tiles->empty()) {
                m_result.notes.push_back("the texture " + texture + " was not found and is left out");
                return true;
            }
            for (const UdimTileFile& tile : *tiles) {
                files.push_back(tile.path);
            }
        } else if (std::error_code ec; std::filesystem::is_regular_file(source, ec)) {
            files.push_back(source);
        } else {
            m_result.notes.push_back("the texture " + texture + " was not found and is left out");
            return true;
        }
        // Two textures with one file name (/a/skin.png and /b/skin.png) would land on one
        // copy, the second over the first: the later one is copied as skin_2.png, every
        // tile of a set alike (audit 2026-11-25).
        const auto named = [](const std::filesystem::path& file, int copy) {
            if (copy == 1) {
                return file.filename();
            }
            std::string name = utf8(file.filename());
            name.insert(std::min(name.find('.'), name.size()), "_" + std::to_string(copy));
            return fromUtf8(name);
        };
        const auto taken = [&](int copy) {
            return std::any_of(files.begin(), files.end(), [&](const std::filesystem::path& file) {
                const auto it = m_copied.find(named(file, copy));
                return it != m_copied.end() && it->second != file;
            });
        };
        int copy = 1;
        while (taken(copy)) {
            ++copy;
        }
        for (const std::filesystem::path& file : files) {
            const std::filesystem::path target = m_folder / named(file, copy);
            m_copied.emplace(named(file, copy), file);
            std::error_code ec;
            if (!std::filesystem::equivalent(file, target, ec)) {
                std::filesystem::copy_file(file, target, std::filesystem::copy_options::overwrite_existing,
                                           ec);
                if (ec) {
                    m_result.error = "cannot copy " + detail::displayPath(file) + ": " + ec.message();
                    return false;
                }
                m_result.files.push_back(target);
            }
        }
        setMap(material, slot, m_folder / named(source, copy));
        return true;
    }

    // Writes `texels` (in `stack`'s format) per UDIM tile as `<name>.<UDIM>.<ext>`;
    // returns what a material references (the file of a lone 1001 tile, else the set's
    // pattern), or nothing if the texture is empty or failed.
    std::optional<std::filesystem::path> paintImages(const paint::ChannelStack& stack,
                                                     const paint::TiledTexture& texels,
                                                     const std::string& name) {
        paint::PaintLayer copy{0,
                               "",
                               1.0f,
                               true,
                               false,
                               paint::BlendMode::Normal,
                               paint::TiledTexture(stack.format(), stack.side())};
        for (const paint::TileKey key : texels.keys()) {
            copy.texels.put(key, texels.find(key));
        }
        std::string error;
        const std::optional<std::vector<paint::UdimImage>> images = paint::layerToImages(stack, copy, error);
        if (!images) {
            m_result.error = error;
            return std::nullopt;
        }
        if (images->empty()) {
            return std::nullopt;
        }
        const char* extension = stack.format().type == PixelType::Float32 ? ".exr" : ".png";
        const std::filesystem::path pattern =
            m_folder / fromUtf8(name + "." + std::string(kUdimToken) + extension);
        for (const paint::UdimImage& image : *images) {
            const std::filesystem::path file = udimTilePath(pattern, image.udim);
            if (std::string failed = writeImage(file, image.image); !failed.empty()) {
                m_result.error = failed;
                return std::nullopt;
            }
            m_result.files.push_back(file);
        }
        if (images->size() == 1 && images->front().udim == kFirstUdim) {
            return udimTilePath(pattern, kFirstUdim);
        }
        m_result.notes.push_back(name + " spans several UDIM tiles; the material names them as " +
                                 utf8(pattern.filename()) +
                                 ", which Maya and Arnold read and some OBJ readers do not");
        return pattern;
    }

    bool paint(const paint::PaintDocument& document, const std::string& object, ExportMaterial& material) {
        for (const auto& [channel, stack] : document.channels()) {
            const std::string base =
                m_stem + "_" + object + "_" + std::string(paint::paintChannelId(channel));
            const std::optional<MapSlot> slot = slotOf(channel);
            if (!slot) {
                m_result.notes.push_back(base + ": " + std::string(paint::paintChannelName(channel)) +
                                         " has no OBJ or FBX slot and is not exported");
                continue;
            }
            const std::optional<std::filesystem::path> composite =
                paintImages(stack, stack.composite(), base);
            if (!m_result.error.empty()) {
                return false;
            }
            if (composite) {
                setMap(material, *slot, *composite);
            }
            if (m_options.paintLayers == LayerExport::PerLayer) {
                for (const paint::PaintLayer& layer : stack.layers()) {
                    paintImages(stack, layer.texels, base + "_" + fileNamePart(layer.name));
                    if (!m_result.error.empty()) {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    std::string meshFile(const std::filesystem::path& path, const ExportScene& scene) {
        std::string extension = utf8(path.extension());
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return extension == ".fbx" ? writeFbxScene(path, scene) : writeObjScene(path, scene);
    }

    const std::filesystem::path& folder() const { return m_folder; }
    const std::string& stem() const { return m_stem; }

  private:
    const ExportOptions& m_options;
    ExportResult& m_result;
    std::filesystem::path m_folder;
    std::string m_stem;
    std::map<std::filesystem::path, std::filesystem::path> m_copied; // copy's name -> its source
};

ExportMaterial exportMaterial(const Material& material, const std::string& object) {
    ExportMaterial out;
    out.name = object + "_" + fileNamePart(material.name);
    out.diffuse = material.channel(MaterialChannel::Diffuse).value;
    out.specular = material.channel(MaterialChannel::Specular).value;
    out.gloss = std::clamp(material.channel(MaterialChannel::Gloss).value.x, 0.0f, 1.0f);
    return out;
}

} // namespace

std::string fileNamePart(std::string_view name) {
    std::string out(name);
    for (char& c : out) {
        const auto u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '-' || c == '_' || u >= 0x80)) {
            c = '_';
        }
    }
    return out.empty() ? std::string("unnamed") : out;
}

std::vector<Vec3> levelPositionsWithLayer(const MultiresMesh& mesh, std::size_t level, uint32_t layer) {
    const MultiresLevel& data = mesh.levelData(level);
    const SculptLayer* only = level == 0 ? nullptr : data.layers.find(layer);
    if (level == 0 || (layer != kBaseDetail && only == nullptr)) {
        return data.mesh->positions;
    }
    std::vector<Vec3> positions(data.mesh->positions.size());
    for (uint32_t v = 0; v < positions.size(); ++v) {
        // layeredOffset's expression with one layer, visible or not.
        Vec3 total = data.detail[v];
        if (only != nullptr) {
            const Vec3 offset = only->offsets.at(v);
            if (isNonZero(offset)) {
                total = total + offset * only->opacity;
            }
        }
        positions[v] = data.smoothed[v] + data.frames[v].toWorld(total);
    }
    return positions;
}

ExportResult exportScene(const ExportInput& input, const ExportOptions& options) {
    ExportResult result;
    if (input.scene == nullptr) {
        result.error = "there is nothing to export";
        return result;
    }
    Exporter exporter(options, result);
    struct Object {
        std::size_t index;
        std::size_t level;
        std::string filePart;
        const std::vector<uint32_t>* sourceVertex = nullptr; // decimated: each vertex's in the level
    };
    // Decimated copies (options.decimateRatio), kept while the files are written.
    std::deque<remesh::DecimateResult> decimated;
    std::vector<Object> objects;
    ExportScene scene;
    for (std::size_t n = 0; n < input.scene->objects.size(); ++n) {
        const SceneObject& object = input.scene->objects[n];
        if (options.visibleOnly && !object.visible) {
            continue;
        }
        std::size_t level = object.mesh.activeLevel();
        if (options.level) {
            level = std::min(*options.level, object.mesh.highestLevel());
            if (level < *options.level) {
                result.notes.push_back(object.name + " has no level " + std::to_string(*options.level) +
                                       "; its level " + std::to_string(level) + " is exported");
            }
        }
        if (!object.mesh.isCurrent(level)) {
            result.error =
                "level " + std::to_string(level) + " of " + object.name +
                " is waiting to be updated after an edit below it; show that level, then export again";
            return result;
        }
        const std::string filePart = fileNamePart(object.name);
        const Material material =
            n < input.materials.size() && input.materials[n] ? *input.materials[n] : defaultMaterial();
        ExportMaterial exported = exportMaterial(material, filePart);
        for (std::size_t c = 0; c < kMaterialChannelCount; ++c) {
            const auto channel = static_cast<MaterialChannel>(c);
            const MaterialChannelSlot& slot = material.channel(channel);
            if (slot.enabled && !slot.texture.empty() &&
                !exporter.texture(slot.texture, exported, slotOf(channel))) {
                return result;
            }
        }
        if (n < input.paint.size() && input.paint[n] != nullptr &&
            !exporter.paint(*input.paint[n], filePart, exported)) {
            return result;
        }
        if (object.mesh.level(level).uvs.empty() && !exported.maps.empty()) {
            result.notes.push_back(object.name + " has no UVs, so its maps cannot be applied");
        }
        scene.materials.push_back(std::move(exported));
        const Mesh* topology = &object.mesh.level(level);
        const std::vector<uint32_t>* sourceVertex = nullptr;
        if (options.decimateRatio) {
            Mesh copy; // the level as shown, without its mask: what is written
            copy.positions = topology->positions;
            copy.faces = topology->faces;
            copy.corners = topology->corners;
            copy.uvs = topology->uvs;
            remesh::DecimateOptions decimation;
            decimation.ratio = *options.decimateRatio;
            const remesh::DecimateResult& reduced =
                decimated.emplace_back(remesh::decimate(copy, decimation));
            if (!reduced.ok) {
                result.error = "cannot decimate " + object.name + ": " + reduced.error;
                return result;
            }
            result.notes.push_back(object.name + " is decimated from " +
                                   std::to_string(reduced.inputTriangles) + " to " +
                                   std::to_string(reduced.mesh.faceCount()) + " triangles");
            topology = &reduced.mesh;
            sourceVertex = &reduced.sourceVertex;
        }
        scene.meshes.push_back(
            ExportMesh{object.name, topology, topology->positions, scene.materials.size() - 1});
        objects.push_back({n, level, filePart, sourceVertex});
    }
    if (scene.meshes.empty()) {
        result.error = "there is no visible object to export";
        return result;
    }
    if (std::string failed = exporter.meshFile(options.path, scene); !failed.empty()) {
        result.error = failed;
        return result;
    }
    result.files.insert(result.files.begin(), options.path);

    if (options.sculptLayers == LayerExport::PerLayer) {
        for (std::size_t i = 0; i < objects.size(); ++i) {
            const MultiresMesh& mesh = input.scene->objects[objects[i].index].mesh;
            for (const SculptLayer& layer : mesh.layers(objects[i].level).layers) {
                std::vector<Vec3> positions = levelPositionsWithLayer(mesh, objects[i].level, layer.id);
                if (const std::vector<uint32_t>* kept = objects[i].sourceVertex) {
                    std::vector<Vec3> reduced(kept->size());
                    for (std::size_t v = 0; v < kept->size(); ++v) {
                        reduced[v] = positions[(*kept)[v]];
                    }
                    positions = std::move(reduced);
                }
                ExportScene single;
                single.materials.push_back(scene.materials[i]);
                single.meshes.push_back(ExportMesh{scene.meshes[i].name + "_" + layer.name,
                                                   scene.meshes[i].topology, positions, 0});
                const std::filesystem::path file =
                    exporter.folder() / fromUtf8(exporter.stem() + "_" + objects[i].filePart + "_" +
                                                 fileNamePart(layer.name) + utf8(options.path.extension()));
                if (std::string failed = exporter.meshFile(file, single); !failed.empty()) {
                    result.error = failed;
                    return result;
                }
                result.files.push_back(file);
            }
        }
    }
    return result;
}

} // namespace cumadh::io
