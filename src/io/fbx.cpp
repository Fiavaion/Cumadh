#include "io/fbx.h"

#include "io/file_util.h"

#include <ufbx.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace cre::io {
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

struct MergeState {
    Mesh& mesh;
    std::vector<uint32_t> faceVerts;
    std::vector<Vec2> faceUvs;
};

// Appends one instance of `source` (placed by `node`) to the merged mesh.
std::string appendInstance(const ufbx_node& node, const ufbx_mesh& source, MergeState& state) {
    Mesh& mesh = state.mesh;
    const std::size_t base = mesh.positions.size();
    if (base + source.num_vertices > std::numeric_limits<uint32_t>::max()) {
        return "the scene has more than 2^32 vertices";
    }

    const ufbx_matrix& toWorld = node.geometry_to_world;
    mesh.positions.reserve(base + source.num_vertices);
    for (std::size_t i = 0; i < source.vertices.count; ++i) {
        const ufbx_vec3 p = ufbx_transform_position(&toWorld, source.vertices.data[i]);
        const Vec3 position{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
        if (!detail::isFinitePosition(position)) {
            return "mesh '" + std::string(node.name.data, node.name.length) +
                   "': " + std::string(detail::kNonFinitePosition);
        }
        mesh.positions.push_back(position);
    }

    const bool mirrored = ufbx_matrix_determinant(&toWorld) < 0.0;
    const bool sourceHasUvs = source.vertex_uv.exists;
    for (std::size_t f = 0; f < source.faces.count; ++f) {
        const ufbx_face face = source.faces.data[f];
        if (face.num_indices < 3) {
            continue; // a point or line, not a surface
        }
        state.faceVerts.clear();
        state.faceUvs.clear();
        for (uint32_t k = 0; k < face.num_indices; ++k) {
            const uint32_t index = face.index_begin + (mirrored ? face.num_indices - 1 - k : k);
            state.faceVerts.push_back(static_cast<uint32_t>(base + source.vertex_indices.data[index]));
            if (sourceHasUvs) {
                const ufbx_vec2 uv = ufbx_get_vertex_vec2(&source.vertex_uv, index);
                state.faceUvs.push_back(Vec2{static_cast<float>(uv.x), static_cast<float>(uv.y)});
            }
        }

        // As in the OBJ reader: once any face has UVs, every corner gets one, and the
        // corners added before that are padded with (0, 0).
        const bool storeUvs = sourceHasUvs || !mesh.uvs.empty();
        if (storeUvs) {
            mesh.uvs.resize(mesh.corners.size());
        }
        mesh.addFace(state.faceVerts);
        if (storeUvs) {
            if (sourceHasUvs) {
                mesh.uvs.insert(mesh.uvs.end(), state.faceUvs.begin(), state.faceUvs.end());
            } else {
                mesh.uvs.resize(mesh.corners.size());
            }
        }
    }
    return {};
}

} // namespace

MeshReadResult readFbx(std::string_view data) {
    MeshReadResult result;

    ufbx_load_opts options{}; // zero means "default" for every ufbx option
    options.target_axes = ufbx_axes_right_handed_y_up;
    ufbx_error error{};
    const ScenePtr scene(ufbx_load_memory(data.data(), data.size(), &options, &error));
    if (!scene) {
        result.error = "cannot read FBX: " + describe(error);
        return result;
    }

    MergeState state{result.mesh, {}, {}};
    bool sawMesh = false;
    for (std::size_t i = 0; i < scene->nodes.count; ++i) {
        const ufbx_node* node = scene->nodes.data[i];
        if (node->mesh == nullptr) {
            continue;
        }
        sawMesh = true;
        if (std::string message = appendInstance(*node, *node->mesh, state); !message.empty()) {
            result.error = std::move(message);
            result.mesh = Mesh{};
            return result;
        }
    }
    if (!sawMesh || result.mesh.faces.empty()) {
        result.error = "the FBX file contains no polygon meshes";
        result.mesh = Mesh{};
    }
    return result;
}

MeshReadResult loadFbxFile(const std::filesystem::path& path) {
    // Read the bytes ourselves so the path goes through std::filesystem's Unicode
    // handling, like every other reader.
    std::string data;
    if (std::string error = detail::readWholeFile(path, data); !error.empty()) {
        return MeshReadResult{Mesh{}, std::move(error)};
    }
    return readFbx(data);
}

} // namespace cre::io
