#include "io/export/obj_export.h"

#include "io/file_util.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <system_error>

namespace cumadh::io {

namespace {

void appendNumber(std::string& out, float value) {
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

void appendIndex(std::string& out, uint64_t index) {
    char buffer[24];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), index);
    out.append(buffer, result.ptr);
}

// OBJ and MTL names end at white space.
std::string objName(std::string_view name) {
    std::string out(name);
    std::replace_if(out.begin(), out.end(), [](unsigned char c) { return c <= ' '; }, '_');
    return out.empty() ? std::string("unnamed") : out;
}

const char* mtlKey(MapSlot slot) {
    switch (slot) {
    case MapSlot::Diffuse: return "map_Kd";
    case MapSlot::Specular: return "map_Ks";
    case MapSlot::Gloss: return "map_Ns";
    case MapSlot::Bump: return "bump";
    case MapSlot::Normal: return "norm";
    case MapSlot::Reflection: return "refl";
    case MapSlot::Emissive: return "map_Ke";
    case MapSlot::Opacity: return "map_d";
    case MapSlot::Displacement: return "disp";
    }
    return "map_Kd";
}

void appendColour(std::string& out, const char* key, Vec3 c) {
    out += key;
    for (float v : {c.x, c.y, c.z}) {
        out += ' ';
        appendNumber(out, v);
    }
    out += '\n';
}

std::string writeFileVia(const std::filesystem::path& path, const std::string& text) {
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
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

} // namespace

std::string mtlText(const ExportScene& scene, const std::filesystem::path& folder) {
    std::string out = "# Cumadh material library\n";
    for (const ExportMaterial& material : scene.materials) {
        out += "\nnewmtl " + objName(material.name) + "\n";
        appendColour(out, "Kd", material.diffuse);
        appendColour(out, "Ks", material.specular);
        out += "Ns ";
        appendNumber(out, 1000.0f * material.gloss * material.gloss);
        out += "\nd 1\nillum 2\n";
        const bool hasNormal = std::any_of(material.maps.begin(), material.maps.end(),
                                           [](const auto& map) { return map.first == MapSlot::Normal; });
        for (const auto& [slot, file] : material.maps) {
            if (slot == MapSlot::Bump && hasNormal) {
                continue;
            }
            const std::string reference = mapReference(file, folder);
            out += std::string(mtlKey(slot)) + " " + reference + "\n";
            if (slot == MapSlot::Normal) {
                out += "map_Bump " + reference + "\n";
            }
        }
    }
    return out;
}

std::string writeObjScene(const std::filesystem::path& path, const ExportScene& scene) {
    for (const ExportMesh& mesh : scene.meshes) {
        if (mesh.topology == nullptr || mesh.positions.size() != mesh.topology->vertexCount() ||
            (mesh.material && *mesh.material >= scene.materials.size())) {
            return "cannot write " + detail::displayPath(path) + ": a mesh is incomplete";
        }
    }
    std::filesystem::path library = path;
    library.replace_extension(".mtl");
    std::string out = "# Cumadh\n";
    if (!scene.materials.empty()) {
        const std::u8string name = library.filename().u8string();
        out += "mtllib " + std::string(name.begin(), name.end()) + "\n";
    }
    uint64_t vertexBase = 0;
    uint64_t uvBase = 0;
    for (const ExportMesh& mesh : scene.meshes) {
        const Mesh& topology = *mesh.topology;
        out += "o " + objName(mesh.name) + "\n";
        for (const Vec3& p : mesh.positions) {
            out += 'v';
            for (float v : {p.x, p.y, p.z}) {
                out += ' ';
                appendNumber(out, v);
            }
            out += '\n';
        }
        const bool hasUvs = !topology.uvs.empty();
        for (const Vec2& uv : topology.uvs) {
            out += "vt ";
            appendNumber(out, uv.x);
            out += ' ';
            appendNumber(out, uv.y);
            out += '\n';
        }
        if (mesh.material) {
            out += "usemtl " + objName(scene.materials[*mesh.material].name) + "\n";
        }
        for (uint32_t f = 0; f < topology.faceCount(); ++f) {
            const Face& face = topology.faces[f];
            out += 'f';
            for (uint32_t c = 0; c < face.cornerCount; ++c) {
                out += ' ';
                appendIndex(out, vertexBase + topology.corners[face.firstCorner + c] + 1);
                if (hasUvs) {
                    out += '/';
                    appendIndex(out, uvBase + face.firstCorner + c + 1);
                }
            }
            out += '\n';
        }
        vertexBase += mesh.positions.size();
        uvBase += topology.uvs.size();
    }
    if (!scene.materials.empty()) {
        if (std::string failed = writeFileVia(library, mtlText(scene, path.parent_path())); !failed.empty()) {
            return failed;
        }
    }
    return writeFileVia(path, out);
}

std::string mapReference(const std::filesystem::path& map, const std::filesystem::path& folder) {
    std::filesystem::path shown = map;
    if (!folder.empty()) {
        const std::filesystem::path relative =
            map.lexically_normal().lexically_relative(folder.lexically_normal());
        if (!relative.empty() && *relative.begin() != "..") {
            shown = relative;
        }
    }
    const std::u8string text = shown.generic_u8string();
    return std::string(text.begin(), text.end());
}

} // namespace cumadh::io
