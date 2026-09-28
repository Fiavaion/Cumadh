#include "core/scene/scene.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace cre {
namespace {

constexpr std::size_t kMaxIndexed = std::numeric_limits<uint32_t>::max();

bool fitsIn32Bits(std::size_t vertices, std::size_t corners) {
    return vertices <= kMaxIndexed && corners <= kMaxIndexed;
}

bool nameTaken(const std::vector<SceneObject>& objects, const std::string& name) {
    for (const SceneObject& object : objects) {
        if (object.name == name) {
            return true;
        }
    }
    return false;
}

} // namespace

std::string uniqueObjectName(const std::vector<SceneObject>& objects, std::string_view base) {
    const std::string stem = base.empty() ? std::string("mesh") : std::string(base);
    if (!nameTaken(objects, stem)) {
        return stem;
    }
    for (std::size_t suffix = 2;; ++suffix) {
        std::string candidate = stem + "_" + std::to_string(suffix);
        if (!nameTaken(objects, candidate)) {
            return candidate;
        }
    }
}

bool appendMesh(Mesh& target, const Mesh& source) {
    if (!fitsIn32Bits(target.positions.size() + source.positions.size(),
                      target.corners.size() + source.corners.size())) {
        return false;
    }
    const auto vertexBase = static_cast<uint32_t>(target.positions.size());
    const auto cornerBase = static_cast<uint32_t>(target.corners.size());
    const bool keepUvs = !target.uvs.empty() || !source.uvs.empty();

    target.positions.insert(target.positions.end(), source.positions.begin(), source.positions.end());
    target.faces.reserve(target.faces.size() + source.faces.size());
    for (const Face& face : source.faces) {
        target.faces.push_back(Face{face.firstCorner + cornerBase, face.cornerCount});
    }
    target.corners.reserve(target.corners.size() + source.corners.size());
    for (const uint32_t vertex : source.corners) {
        target.corners.push_back(vertex + vertexBase);
    }
    if (keepUvs) {
        target.uvs.resize(cornerBase); // pads the target's own corners if it had no UVs
        if (source.uvs.empty()) {
            target.uvs.resize(target.corners.size());
        } else {
            target.uvs.insert(target.uvs.end(), source.uvs.begin(), source.uvs.end());
        }
    }
    return true;
}

bool combineObjects(Scene& scene, std::string name) {
    if (scene.objects.empty()) {
        return true;
    }
    std::size_t vertices = 0;
    std::size_t faces = 0;
    std::size_t corners = 0;
    bool anyUvs = false;
    for (const SceneObject& object : scene.objects) {
        vertices += object.mesh.positions.size();
        faces += object.mesh.faces.size();
        corners += object.mesh.corners.size();
        anyUvs = anyUvs || !object.mesh.uvs.empty();
    }
    if (!fitsIn32Bits(vertices, corners)) {
        return false;
    }

    // Reserve everything first: if memory runs out, it runs out here, with the scene
    // still whole. The appends below then never reallocate.
    SceneObject combined{std::move(name), Mesh{}, true};
    combined.mesh.positions.reserve(vertices);
    combined.mesh.faces.reserve(faces);
    combined.mesh.corners.reserve(corners);
    if (anyUvs) {
        combined.mesh.uvs.reserve(corners);
    }
    for (SceneObject& object : scene.objects) {
        appendMesh(combined.mesh, object.mesh); // cannot fail: the totals fit
        object.mesh = Mesh{};
    }
    scene.objects.clear();
    scene.objects.push_back(std::move(combined));
    return true;
}

} // namespace cre
