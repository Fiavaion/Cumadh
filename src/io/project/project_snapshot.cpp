// Copying what a .cumadh stores out of a scene, and writing the copy (project_snapshot.h,
// ADR-028).

#include "io/project/project_snapshot.h"

#include "io/file_util.h"
#include "io/project/project_layout.h"
#include "io/project/project_source.h"
#include "paint/channel.h"
#include "paint/paint_persistence.h"

#include <stdexcept>
#include <string>

namespace cumadh::io {

using project::LevelSource;
using project::ObjectSource;
using project::PaintChannelCopy;
using project::PaintImageCopy;

struct ProjectSnapshot::Contents {
    struct Level {
        std::size_t vertices = 0;
        std::vector<Vec3> detail;
        LayerStack layers;
        std::vector<float> freeze;
    };
    struct Object {
        std::string name;
        bool visible = true;
        std::size_t activeLevel = 0;
        Mesh base;
        UvControls uvControls;
        std::optional<GuideCurves> guides;
        std::vector<Level> levels;
        std::optional<Material> material;
        std::vector<PaintChannelCopy> paint;
    };
    std::vector<Object> objects;
    ProjectSettings settings;
    uint64_t bytes = 0;
    // Views of the copies above, made once they are complete (nothing moves afterwards).
    project::ProjectSource source;
};

ProjectSnapshot::ProjectSnapshot(std::unique_ptr<Contents> contents) : m_contents(std::move(contents)) {}
ProjectSnapshot::~ProjectSnapshot() = default;

uint64_t ProjectSnapshot::bytes() const { return m_contents->bytes; }

namespace {

template <typename T>
uint64_t bytesOf(const std::vector<T>& values) {
    return uint64_t{values.size()} * sizeof(T);
}

uint64_t baseBytes(const Mesh& mesh) {
    return bytesOf(mesh.positions) + bytesOf(mesh.faces) + bytesOf(mesh.corners) + bytesOf(mesh.uvs) +
           bytesOf(mesh.freeze);
}

uint64_t paintBytes(const paint::PaintDocument& document) {
    uint64_t bytes = 0;
    for (const auto& [channel, stack] : document.channels()) {
        const auto side = static_cast<uint64_t>(stack.side());
        const uint64_t image = side * side * static_cast<uint64_t>(stack.format().channels) *
                               bytesPerSample(stack.format().type);
        for (const paint::PaintLayer& layer : stack.layers()) {
            bytes += image * layer.texels.udims().size();
        }
    }
    return bytes;
}

// What the copy of `object` holds, from its counts.
uint64_t objectBytes(const SceneObject& object, const paint::PaintDocument* paint) {
    const MultiresMesh& mesh = object.mesh;
    uint64_t bytes = baseBytes(mesh.base()) + bytesOf(object.uvControls.protect) +
                     bytesOf(object.uvControls.attract) + bytesOf(object.uvControls.seams) +
                     bytesOf(object.uvControls.density) +
                     uint64_t{object.guides.pointCount()} * sizeof(SurfaceAnchor);
    for (std::size_t k = 1; k < mesh.levelCount(); ++k) {
        const MultiresLevel& level = mesh.levelData(k);
        bytes += bytesOf(level.detail) + bytesOf(level.mesh->freeze) + level.layers.byteSize();
    }
    return bytes + (paint != nullptr ? paintBytes(*paint) : 0);
}

std::vector<PaintChannelCopy> copyPaint(std::size_t n, const paint::PaintDocument& document) {
    std::vector<PaintChannelCopy> copies;
    for (const auto& [channel, stack] : document.channels()) {
        PaintChannelCopy copy{project::paintChannelEntry(n, channel), paint::channelToJson(stack), {}};
        for (const paint::PaintLayer& layer : stack.layers()) {
            std::string error;
            std::optional<std::vector<paint::UdimImage>> images = paint::layerToImages(stack, layer, error);
            if (!images) {
                // The image code's own reason, which need not be memory (review F7).
                throw SnapshotError("the " + std::string(paint::paintChannelName(channel)) +
                                    " paint layer \"" + layer.name + "\" could not be copied: " + error);
            }
            for (paint::UdimImage& image : *images) {
                copy.images.push_back(PaintImageCopy{project::paintImageEntry(n, stack, layer.id, image.udim),
                                                     std::move(image.image)});
            }
        }
        copies.push_back(std::move(copy));
    }
    return copies;
}

} // namespace

uint64_t estimateSnapshotBytes(const ProjectSave& project) {
    uint64_t bytes = 0;
    if (project.scene != nullptr) {
        for (std::size_t n = 0; n < project.scene->objects.size(); ++n) {
            bytes +=
                objectBytes(project.scene->objects[n], n < project.paint.size() ? project.paint[n] : nullptr);
        }
    }
    return bytes;
}

std::unique_ptr<ProjectSnapshot> snapshotProject(const ProjectSave& project) {
    auto contents = std::make_unique<ProjectSnapshot::Contents>();
    contents->settings = project.settings;
    const std::size_t count = project.scene != nullptr ? project.scene->objects.size() : 0;
    contents->objects.reserve(count);
    for (std::size_t n = 0; n < count; ++n) {
        const SceneObject& object = project.scene->objects[n];
        const MultiresMesh& mesh = object.mesh;
        const paint::PaintDocument* paint = n < project.paint.size() ? project.paint[n] : nullptr;
        ProjectSnapshot::Contents::Object& copy = contents->objects.emplace_back();
        copy.name = object.name;
        copy.visible = object.visible;
        copy.activeLevel = mesh.activeLevel();
        const Mesh& base = mesh.base();
        copy.base.positions = base.positions;
        copy.base.faces = base.faces;
        copy.base.corners = base.corners;
        copy.base.uvs = base.uvs;
        copy.base.freeze = base.freeze;
        copy.uvControls = object.uvControls;
        if (!object.guides.empty() && object.guides.matches(base)) {
            copy.guides = object.guides;
        }
        copy.levels.reserve(mesh.levelCount());
        for (std::size_t k = 1; k < mesh.levelCount(); ++k) {
            const MultiresLevel& level = mesh.levelData(k);
            copy.levels.push_back(
                {level.mesh->vertexCount(), level.detail, level.layers, level.mesh->freeze});
        }
        copy.material = n < project.settings.materials.size() ? project.settings.materials[n] : std::nullopt;
        if (paint != nullptr) {
            copy.paint = copyPaint(n, *paint);
        }
        contents->bytes += objectBytes(object, paint);
    }

    project::ProjectSource& source = contents->source;
    source.settings = &contents->settings;
    for (const ProjectSnapshot::Contents::Object& copy : contents->objects) {
        ObjectSource view;
        view.name = &copy.name;
        view.visible = copy.visible;
        view.activeLevel = copy.activeLevel;
        view.base = &copy.base;
        view.uvControls = &copy.uvControls;
        view.guides = copy.guides ? &*copy.guides : nullptr;
        for (const ProjectSnapshot::Contents::Level& level : copy.levels) {
            view.levels.push_back(LevelSource{level.vertices, level.detail, &level.layers, level.freeze, {}});
        }
        view.material = copy.material;
        view.paintCopies = copy.paint;
        source.objects.push_back(std::move(view));
    }
    return std::make_unique<ProjectSnapshot>(std::move(contents));
}

ProjectSaveResult writeProjectSnapshot(const std::filesystem::path& path, const ProjectSnapshot& snapshot,
                                       const ProjectControl& control) {
    return project::writeProject(path, snapshot.contents().source, control);
}

} // namespace cumadh::io
