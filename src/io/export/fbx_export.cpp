#include "io/export/fbx_export.h"

#include "io/file_util.h"

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string_view>
#include <system_error>
#include <vector>

namespace cumadh::io {

namespace {

constexpr uint32_t kVersion = 7400;
// A 13-byte record of zeros ends a list of child nodes (and the top-level list).
constexpr std::size_t kNullRecord = 13;
// The file id, creation time and footer id readers expect together (the values of a
// file written at the epoch; no reader checks them against a real date).
constexpr std::array<uint8_t, 16> kFileId = {0x28, 0xb3, 0x2a, 0xeb, 0xb6, 0x24, 0xcc, 0xc2,
                                             0xbf, 0xc8, 0xb0, 0x2a, 0xa9, 0x2b, 0xfc, 0xf1};
constexpr std::string_view kCreationTime = "1970-01-01 10:00:00:000";
constexpr std::array<uint8_t, 16> kFooterId = {0xfa, 0xbc, 0xab, 0x09, 0xd0, 0xc8, 0xd4, 0x66,
                                               0xb1, 0x76, 0xfb, 0x83, 0x1c, 0xf7, 0x26, 0x7e};
constexpr std::array<uint8_t, 16> kFooterMagic = {0xf8, 0x5a, 0x8c, 0x6a, 0xde, 0xf5, 0xd9, 0x7e,
                                                  0xec, 0xe9, 0x0c, 0xe3, 0x75, 0x8f, 0x29, 0x0b};

// Binary FBX nodes: name, typed properties, then children, each node prefixed by the
// absolute offset of its end, its property count and the properties' byte length.
class NodeWriter {
  public:
    NodeWriter() {
        const std::string_view magic = "Kaydara FBX Binary  ";
        m_out.insert(m_out.end(), magic.begin(), magic.end());
        m_out.push_back(0x00);
        m_out.push_back(0x1a);
        m_out.push_back(0x00);
        u32(kVersion);
    }

    void begin(std::string_view name) {
        if (!m_open.empty()) {
            closeProperties(m_open.back());
            m_open.back().children = true;
        }
        Open node;
        node.start = m_out.size();
        // One resize for the 12 header bytes (patched in end()) and the name's length byte:
        // a resize followed by push_back trips GCC 13's -Wstringop-overflow at -O3.
        m_out.resize(m_out.size() + 13);
        m_out.back() = static_cast<uint8_t>(name.size());
        m_out.insert(m_out.end(), name.begin(), name.end());
        node.propertiesStart = m_out.size();
        m_open.push_back(node);
    }
    void end() {
        Open node = m_open.back();
        m_open.pop_back();
        closeProperties(node);
        if (node.children || node.properties == 0) {
            m_out.resize(m_out.size() + kNullRecord);
        }
        patch(node.start, static_cast<uint32_t>(m_out.size()));
        patch(node.start + 4, node.properties);
        patch(node.start + 8, node.propertiesLength);
    }
    // A node holding only properties: leaf("Version", 232) and so on.
    template <typename... Values>
    void leaf(std::string_view name, const Values&... values) {
        begin(name);
        (property(values), ...);
        end();
    }

    void property(int32_t v) { scalar('I', std::bit_cast<uint32_t>(v)); }
    void property(int64_t v) { scalar('L', std::bit_cast<uint64_t>(v)); }
    void property(double v) { scalar('D', std::bit_cast<uint64_t>(v)); }
    void property(bool v) {
        typeCode('C');
        m_out.push_back(v ? 1 : 0);
    }
    void property(std::string_view text) { bytes('S', text.data(), text.size()); }
    void property(const char* text) { property(std::string_view(text)); }
    void property(const std::string& text) { property(std::string_view(text)); }
    void raw(std::span<const uint8_t> data) { bytes('R', data.data(), data.size()); }
    void property(std::span<const double> values) { array('d', values); }
    void property(std::span<const int32_t> values) { array('i', values); }

    std::vector<uint8_t> finish() {
        m_out.resize(m_out.size() + kNullRecord);
        m_out.insert(m_out.end(), kFooterId.begin(), kFooterId.end());
        const std::size_t padding = 16 - (m_out.size() % 16);
        m_out.resize(m_out.size() + padding);
        u32(kVersion);
        m_out.resize(m_out.size() + 120);
        m_out.insert(m_out.end(), kFooterMagic.begin(), kFooterMagic.end());
        return std::move(m_out);
    }

  private:
    struct Open {
        std::size_t start = 0;
        std::size_t propertiesStart = 0;
        uint32_t properties = 0;
        uint32_t propertiesLength = 0;
        bool closed = false;
        bool children = false;
    };

    void closeProperties(Open& node) {
        if (!node.closed) {
            node.propertiesLength = static_cast<uint32_t>(m_out.size() - node.propertiesStart);
            node.closed = true;
        }
    }
    void typeCode(char code) {
        ++m_open.back().properties;
        m_out.push_back(static_cast<uint8_t>(code));
    }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            m_out.push_back(static_cast<uint8_t>(v >> (8 * i)));
        }
    }
    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            m_out.push_back(static_cast<uint8_t>(v >> (8 * i)));
        }
    }
    void scalar(char code, uint32_t bits) {
        typeCode(code);
        u32(bits);
    }
    void scalar(char code, uint64_t bits) {
        typeCode(code);
        u64(bits);
    }
    void bytes(char code, const void* data, std::size_t size) {
        typeCode(code);
        u32(static_cast<uint32_t>(size));
        const auto* first = static_cast<const uint8_t*>(data);
        m_out.insert(m_out.end(), first, first + size);
    }
    template <typename T>
    void array(char code, std::span<const T> values) {
        typeCode(code);
        u32(static_cast<uint32_t>(values.size()));
        u32(0); // not compressed
        u32(static_cast<uint32_t>(values.size() * sizeof(T)));
        for (const T& v : values) {
            if constexpr (sizeof(T) == 8) {
                u64(std::bit_cast<uint64_t>(v));
            } else {
                u32(std::bit_cast<uint32_t>(v));
            }
        }
    }
    void patch(std::size_t at, uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            m_out[at + static_cast<std::size_t>(i)] = static_cast<uint8_t>(value >> (8 * i));
        }
    }

    std::vector<uint8_t> m_out;
    std::vector<Open> m_open;
};

// "Name\0\1Class": how binary FBX names an object.
std::string objectName(std::string_view name, std::string_view type) {
    std::string out(name);
    out.push_back('\0');
    out.push_back('\1');
    out.append(type);
    return out;
}

const char* materialProperty(MapSlot slot) {
    switch (slot) {
    case MapSlot::Diffuse: return "DiffuseColor";
    case MapSlot::Specular: return "SpecularColor";
    case MapSlot::Gloss: return "ShininessExponent";
    case MapSlot::Bump: return "Bump";
    case MapSlot::Normal: return "NormalMap";
    case MapSlot::Reflection: return "ReflectionFactor";
    case MapSlot::Emissive: return "EmissiveColor";
    case MapSlot::Opacity: return "TransparentColor";
    case MapSlot::Displacement: return "DisplacementColor";
    }
    return "DiffuseColor";
}

// P "<name>", "<type>", "<label>", "A", value...: one entry of a Properties70 list.
void colour(NodeWriter& w, std::string_view name, Vec3 c) {
    w.leaf("P", name, "Color", "", "A", double{c.x}, double{c.y}, double{c.z});
}

void writeHeader(NodeWriter& w) {
    w.begin("FBXHeaderExtension");
    w.leaf("FBXHeaderVersion", int32_t{1003});
    w.leaf("FBXVersion", static_cast<int32_t>(kVersion));
    w.leaf("EncryptionType", int32_t{0});
    w.begin("CreationTimeStamp");
    w.leaf("Version", int32_t{1000});
    w.leaf("Year", int32_t{1970});
    w.leaf("Month", int32_t{1});
    w.leaf("Day", int32_t{1});
    w.leaf("Hour", int32_t{10});
    w.leaf("Minute", int32_t{0});
    w.leaf("Second", int32_t{0});
    w.leaf("Millisecond", int32_t{0});
    w.end();
    w.leaf("Creator", "Cumadh");
    w.end();
    w.begin("FileId");
    w.raw(kFileId);
    w.end();
    w.leaf("CreationTime", kCreationTime);
    w.leaf("Creator", "Cumadh");

    // Y up, -Z forward... in FBX terms: up Y (+), front Z (+), coordinate X (+).
    w.begin("GlobalSettings");
    w.leaf("Version", int32_t{1000});
    w.begin("Properties70");
    const auto axis = [&](std::string_view name, int32_t value) {
        w.leaf("P", name, "int", "Integer", "", value);
    };
    axis("UpAxis", 1);
    axis("UpAxisSign", 1);
    axis("FrontAxis", 2);
    axis("FrontAxisSign", 1);
    axis("CoordAxis", 0);
    axis("CoordAxisSign", 1);
    axis("OriginalUpAxis", 1);
    axis("OriginalUpAxisSign", 1);
    w.leaf("P", "UnitScaleFactor", "double", "Number", "", 1.0);
    w.leaf("P", "OriginalUnitScaleFactor", "double", "Number", "", 1.0);
    w.end();
    w.end();
}

void writeGeometry(NodeWriter& w, int64_t id, const ExportMesh& mesh) {
    const Mesh& topology = *mesh.topology;
    w.begin("Geometry");
    w.property(id);
    w.property(objectName(mesh.name, "Geometry"));
    w.property("Mesh");
    w.leaf("GeometryVersion", int32_t{124});
    std::vector<double> vertices;
    vertices.reserve(mesh.positions.size() * 3);
    for (const Vec3& p : mesh.positions) {
        vertices.insert(vertices.end(), {double{p.x}, double{p.y}, double{p.z}});
    }
    w.begin("Vertices");
    w.property(std::span<const double>(vertices));
    w.end();
    // Polygons: the last corner of each is stored as -(index + 1).
    std::vector<int32_t> polygons;
    polygons.reserve(topology.corners.size());
    for (uint32_t f = 0; f < topology.faceCount(); ++f) {
        const std::span<const uint32_t> corners = topology.faceVertices(f);
        for (std::size_t c = 0; c < corners.size(); ++c) {
            const auto index = static_cast<int32_t>(corners[c]);
            polygons.push_back(c + 1 == corners.size() ? -index - 1 : index);
        }
    }
    w.begin("PolygonVertexIndex");
    w.property(std::span<const int32_t>(polygons));
    w.end();
    const bool hasUvs = !topology.uvs.empty();
    if (hasUvs) {
        std::vector<double> uvs;
        std::vector<int32_t> uvIndex;
        uvs.reserve(topology.corners.size() * 2);
        uvIndex.reserve(topology.corners.size());
        for (uint32_t f = 0; f < topology.faceCount(); ++f) {
            const Face& face = topology.faces[f];
            for (uint32_t c = 0; c < face.cornerCount; ++c) {
                const Vec2 uv = topology.uvs[face.firstCorner + c];
                uvIndex.push_back(static_cast<int32_t>(uvIndex.size()));
                uvs.insert(uvs.end(), {double{uv.x}, double{uv.y}});
            }
        }
        w.begin("LayerElementUV");
        w.property(int32_t{0});
        w.leaf("Version", int32_t{101});
        w.leaf("Name", "UVMap");
        w.leaf("MappingInformationType", "ByPolygonVertex");
        w.leaf("ReferenceInformationType", "IndexToDirect");
        w.begin("UV");
        w.property(std::span<const double>(uvs));
        w.end();
        w.begin("UVIndex");
        w.property(std::span<const int32_t>(uvIndex));
        w.end();
        w.end();
    }
    w.begin("LayerElementMaterial");
    w.property(int32_t{0});
    w.leaf("Version", int32_t{101});
    w.leaf("Name", "");
    w.leaf("MappingInformationType", "AllSame");
    w.leaf("ReferenceInformationType", "IndexToDirect");
    const std::array<int32_t, 1> materials = {0};
    w.begin("Materials");
    w.property(std::span<const int32_t>(materials));
    w.end();
    w.end();
    w.begin("Layer");
    w.property(int32_t{0});
    w.leaf("Version", int32_t{100});
    const auto element = [&](std::string_view type) {
        w.begin("LayerElement");
        w.leaf("Type", type);
        w.leaf("TypedIndex", int32_t{0});
        w.end();
    };
    if (hasUvs) {
        element("LayerElementUV");
    }
    element("LayerElementMaterial");
    w.end();
    w.end();
}

void writeModel(NodeWriter& w, int64_t id, const std::string& name) {
    w.begin("Model");
    w.property(id);
    w.property(objectName(name, "Model"));
    w.property("Mesh");
    w.leaf("Version", int32_t{232});
    w.begin("Properties70");
    w.end();
    w.leaf("MultiLayer", int32_t{0});
    w.leaf("MultiTake", int32_t{0});
    w.leaf("Shading", true);
    w.leaf("Culling", "CullingOff");
    w.end();
}

void writeMaterial(NodeWriter& w, int64_t id, const ExportMaterial& material) {
    w.begin("Material");
    w.property(id);
    w.property(objectName(material.name, "Material"));
    w.property("");
    w.leaf("Version", int32_t{102});
    w.leaf("ShadingModel", "Phong");
    w.leaf("MultiLayer", int32_t{0});
    w.begin("Properties70");
    colour(w, "DiffuseColor", material.diffuse);
    colour(w, "SpecularColor", material.specular);
    // Phong exponent from gloss, as Maya's Phong maps cosine power 2-100.
    w.leaf("P", "ShininessExponent", "double", "Number", "", 2.0 + 98.0 * double{material.gloss});
    w.end();
    w.end();
}

void writeTexture(NodeWriter& w, int64_t textureId, int64_t videoId, const std::string& name,
                  const std::filesystem::path& file, const std::filesystem::path& folder) {
    const std::string absolute = mapReference(file, std::filesystem::path{});
    const std::string relative = mapReference(file, folder);
    w.begin("Texture");
    w.property(textureId);
    w.property(objectName(name, "Texture"));
    w.property("");
    w.leaf("Type", "TextureVideoClip");
    w.leaf("Version", int32_t{202});
    w.leaf("TextureName", objectName(name, "Texture"));
    w.leaf("Media", objectName(name, "Video"));
    w.leaf("FileName", absolute);
    w.leaf("RelativeFilename", relative);
    w.end();
    w.begin("Video");
    w.property(videoId);
    w.property(objectName(name, "Video"));
    w.property("Clip");
    w.leaf("Type", "Clip");
    w.begin("Properties70");
    w.leaf("P", "Path", "KString", "XRefUrl", "", absolute);
    w.end();
    w.leaf("UseMipMap", int32_t{0});
    w.leaf("Filename", absolute);
    w.leaf("RelativeFilename", relative);
    w.end();
}

} // namespace

std::string writeFbxScene(const std::filesystem::path& path, const ExportScene& scene) {
    for (const ExportMesh& mesh : scene.meshes) {
        if (mesh.topology == nullptr || mesh.positions.size() != mesh.topology->vertexCount() ||
            (mesh.material && *mesh.material >= scene.materials.size())) {
            return "cannot write " + detail::displayPath(path) + ": a mesh is incomplete";
        }
    }
    const std::filesystem::path folder = path.parent_path();
    NodeWriter w;
    writeHeader(w);

    // Ids: each object its own, in the order written.
    int64_t nextId = 1'000'000;
    struct Ids {
        int64_t geometry, model;
    };
    std::vector<Ids> meshIds;
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        meshIds.push_back({nextId, nextId + 1});
        nextId += 2;
    }
    std::vector<int64_t> materialIds;
    struct TextureIds {
        int64_t texture, video, material;
        MapSlot slot;
    };
    std::vector<TextureIds> textureIds;
    for (std::size_t m = 0; m < scene.materials.size(); ++m) {
        materialIds.push_back(nextId++);
        for (const auto& [slot, file] : scene.materials[m].maps) {
            textureIds.push_back({nextId, nextId + 1, materialIds.back(), slot});
            nextId += 2;
        }
    }

    w.begin("Definitions");
    w.leaf("Version", int32_t{100});
    w.leaf("Count",
           static_cast<int32_t>(1 + 2 * scene.meshes.size() + materialIds.size() + 2 * textureIds.size()));
    const auto definition = [&](std::string_view type, std::size_t count) {
        if (count > 0) {
            w.begin("ObjectType");
            w.property(type);
            w.leaf("Count", static_cast<int32_t>(count));
            w.end();
        }
    };
    definition("GlobalSettings", 1);
    definition("Geometry", scene.meshes.size());
    definition("Model", scene.meshes.size());
    definition("Material", materialIds.size());
    definition("Texture", textureIds.size());
    definition("Video", textureIds.size());
    w.end();

    w.begin("Objects");
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        writeGeometry(w, meshIds[i].geometry, scene.meshes[i]);
        writeModel(w, meshIds[i].model, scene.meshes[i].name);
    }
    std::size_t texture = 0;
    for (std::size_t m = 0; m < scene.materials.size(); ++m) {
        writeMaterial(w, materialIds[m], scene.materials[m]);
        for (const auto& [slot, file] : scene.materials[m].maps) {
            const std::string name = scene.materials[m].name + "_" + materialProperty(slot);
            writeTexture(w, textureIds[texture].texture, textureIds[texture].video, name, file, folder);
            ++texture;
        }
    }
    w.end();

    w.begin("Connections");
    for (std::size_t i = 0; i < scene.meshes.size(); ++i) {
        w.leaf("C", "OO", meshIds[i].model, int64_t{0});
        w.leaf("C", "OO", meshIds[i].geometry, meshIds[i].model);
        if (scene.meshes[i].material) {
            w.leaf("C", "OO", materialIds[*scene.meshes[i].material], meshIds[i].model);
        }
    }
    for (const TextureIds& ids : textureIds) {
        w.leaf("C", "OP", ids.texture, ids.material, materialProperty(ids.slot));
        w.leaf("C", "OO", ids.video, ids.texture);
    }
    w.end();
    w.begin("Takes");
    w.leaf("Current", "");
    w.end();
    const std::vector<uint8_t> bytes = w.finish();
    if (bytes.size() > std::numeric_limits<uint32_t>::max()) {
        return "cannot write " + detail::displayPath(path) +
               ": the file would pass FBX 7.4's 4 GiB limit; export a lower level or fewer objects";
    }

    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        file.close();
        if (!file) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            return "cannot write " + detail::displayPath(path);
        }
    }
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return "cannot write " + detail::displayPath(path) + ": " + ec.message();
    }
    return {};
}

} // namespace cumadh::io
