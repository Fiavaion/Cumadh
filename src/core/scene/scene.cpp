#include "core/scene/scene.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace cumadh {
namespace {

constexpr std::size_t kMaxIndexed = std::numeric_limits<uint32_t>::max();

// "_02" .. "_99", then "_100", "_101", ... (user decision 2026-09-29).
std::string suffix(std::size_t n) {
    std::string digits = std::to_string(n);
    return n < 10 ? "_0" + digits : "_" + digits;
}

} // namespace

std::string NameAllocator::allocate(std::string_view base) {
    std::string stem = base.empty() ? std::string("mesh") : std::string(base);
    if (m_taken.insert(stem).second) {
        return stem;
    }
    std::size_t& next = m_nextSuffix.try_emplace(stem, 2).first->second;
    for (;; ++next) {
        std::string candidate = stem + suffix(next);
        if (m_taken.insert(candidate).second) {
            ++next;
            return candidate;
        }
    }
}

IndexFit indexFit(std::size_t vertices, std::size_t corners) {
    if (vertices > kMaxIndexed) {
        return IndexFit::TooManyVertices;
    }
    return corners > kMaxIndexed ? IndexFit::TooManyCorners : IndexFit::Fits;
}

IndexFit appendMesh(Mesh& target, const Mesh& source) {
    if (const IndexFit fit = indexFit(target.positions.size() + source.positions.size(),
                                      target.corners.size() + source.corners.size());
        fit != IndexFit::Fits) {
        return fit;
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
    return IndexFit::Fits;
}

IndexFit combineObjects(Scene& scene, std::string name) {
    if (scene.objects.empty()) {
        return IndexFit::Fits;
    }
    std::size_t vertices = 0;
    std::size_t faces = 0;
    std::size_t corners = 0;
    bool anyUvs = false;
    for (const SceneObject& object : scene.objects) {
        const Mesh& base = object.mesh.base();
        vertices += base.positions.size();
        faces += base.faces.size();
        corners += base.corners.size();
        anyUvs = anyUvs || !base.uvs.empty();
    }
    if (const IndexFit fit = indexFit(vertices, corners); fit != IndexFit::Fits) {
        return fit;
    }

    // Reserve everything first: if memory runs out, it runs out here, with the scene
    // still whole. The appends below then never reallocate.
    Mesh combined;
    combined.positions.reserve(vertices);
    combined.faces.reserve(faces);
    combined.corners.reserve(corners);
    if (anyUvs) {
        combined.uvs.reserve(corners);
    }
    for (SceneObject& object : scene.objects) {
        appendMesh(combined, object.mesh.base()); // cannot fail: the totals fit
        object.mesh = MultiresMesh{};
    }
    scene.objects.clear();
    scene.objects.push_back(SceneObject{std::move(name), std::move(combined), true});
    return IndexFit::Fits;
}

} // namespace cumadh
