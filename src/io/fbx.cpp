#include "io/fbx.h"

#include "io/file_util.h"
#include "platform/process_memory.h"

#include <ufbx.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cumadh::io {
namespace {

struct SceneDeleter {
    void operator()(ufbx_scene* scene) const { ufbx_free_scene(scene); }
};
using ScenePtr = std::unique_ptr<ufbx_scene, SceneDeleter>;

std::string describe(const ufbx_error& error) {
    std::string text(error.description.data, error.description.length);
    if (error.info_length > 0) {
        text += ": ";
        text.append(error.info, error.info_length);
    }
    return text;
}

std::string toString(const ufbx_string& text) { return std::string(text.data, text.length); }

// ufbx sets no memory limit of its own, and a crafted FBX (deflate-compressed arrays) can ask
// for far more memory than its size: a third of the computer's RAM each for loading and for
// the result, or 4 GiB each where the OS does not say (release gate 2026-12-08).
std::size_t fbxMemoryLimit() {
    uint64_t limit = uint64_t{4} << 30;
    if (const std::optional<platform::SystemMemory> memory = platform::systemMemory();
        memory && memory->totalBytes > 0) {
        limit = memory->totalBytes / 3;
    }
    return static_cast<std::size_t>(std::min<uint64_t>(limit, std::numeric_limits<std::size_t>::max()));
}

// The object name for a node: its own name, else its mesh's, else "mesh" (made unique
// by the caller).
std::string baseName(const ufbx_node& node, const ufbx_mesh& source) {
    if (node.name.length > 0) {
        return toString(node.name);
    }
    return source.name.length > 0 ? toString(source.name) : std::string("mesh");
}

// Builds the mesh of one node: `source` placed by the node's transform. Returns an
// error message, or an empty string on success.
std::string meshOfInstance(const ufbx_node& node, const ufbx_mesh& source, Mesh& mesh) {
    if (source.num_vertices > std::numeric_limits<uint32_t>::max()) {
        return "mesh '" + toString(node.name) + "' has more than 2^32 vertices";
    }

    const ufbx_matrix& toWorld = node.geometry_to_world;
    mesh.positions.reserve(source.num_vertices);
    for (std::size_t i = 0; i < source.vertices.count; ++i) {
        const ufbx_vec3 p = ufbx_transform_position(&toWorld, source.vertices.data[i]);
        const Vec3 position{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
        if (!detail::isFinitePosition(position)) {
            return "mesh '" + toString(node.name) + "': " + std::string(detail::kNonFinitePosition);
        }
        mesh.positions.push_back(position);
    }

    const bool mirrored = ufbx_matrix_determinant(&toWorld) < 0.0;
    const bool hasUvs = source.vertex_uv.exists;
    std::vector<uint32_t> faceVerts;
    for (std::size_t f = 0; f < source.faces.count; ++f) {
        const ufbx_face face = source.faces.data[f];
        if (face.num_indices < 3) {
            continue; // a point or line, not a surface
        }
        faceVerts.clear();
        for (uint32_t k = 0; k < face.num_indices; ++k) {
            const uint32_t index = face.index_begin + (mirrored ? face.num_indices - 1 - k : k);
            faceVerts.push_back(source.vertex_indices.data[index]);
            if (hasUvs) {
                const ufbx_vec2 uv = ufbx_get_vertex_vec2(&source.vertex_uv, index);
                mesh.uvs.push_back(Vec2{static_cast<float>(uv.x), static_cast<float>(uv.y)});
            }
        }
        mesh.addFace(faceVerts);
    }
    return {};
}

} // namespace

SceneReadResult readFbx(std::string_view data) {
    SceneReadResult result;

    ufbx_load_opts options{}; // zero means "default" for every ufbx option
    options.target_axes = ufbx_axes_right_handed_y_up;
    options.temp_allocator.memory_limit = fbxMemoryLimit();
    options.result_allocator.memory_limit = options.temp_allocator.memory_limit;
    ufbx_error error{};
    const ScenePtr scene(ufbx_load_memory(data.data(), data.size(), &options, &error));
    if (!scene) {
        if (error.type == UFBX_ERROR_MEMORY_LIMIT) {
            result.error = "cannot read FBX: it needs more memory than Cumadh allows an import (" +
                           std::to_string(options.temp_allocator.memory_limit >> 20) + " MB)";
        } else {
            result.error = "cannot read FBX: " + describe(error);
        }
        return result;
    }

    // Depth first from the root, so objects come in outliner order (ufbx's own node
    // list is sorted by depth instead).
    std::vector<SceneObject>& objects = result.scene.objects;
    NameAllocator names;
    std::vector<const ufbx_node*> pending{scene->root_node};
    while (!pending.empty()) {
        const ufbx_node* node = pending.back();
        pending.pop_back();
        for (std::size_t c = node->children.count; c > 0; --c) {
            pending.push_back(node->children.data[c - 1]); // first child on top
        }
        if (node->mesh == nullptr) {
            continue;
        }
        Mesh mesh;
        if (std::string message = meshOfInstance(*node, *node->mesh, mesh); !message.empty()) {
            result.error = std::move(message);
            objects.clear();
            return result;
        }
        if (mesh.faces.empty()) {
            continue; // points or lines only
        }
        objects.push_back(SceneObject{names.allocate(baseName(*node, *node->mesh)), std::move(mesh), true});
    }
    if (objects.empty()) {
        result.error = "the FBX file contains no polygon meshes";
    }
    return result;
}

SceneReadResult loadFbxFile(const std::filesystem::path& path) {
    // Read the bytes ourselves so the path goes through std::filesystem's Unicode
    // handling, like every other reader.
    std::string data;
    if (std::string error = detail::readWholeFile(path, data); !error.empty()) {
        SceneReadResult result;
        result.error = std::move(error);
        return result;
    }
    return readFbx(data);
}

} // namespace cumadh::io
