// Writing a .cumadh project (project.h, ADR-020): views of what is written (project_source.h)
// through one entry writer, for Save and autosave alike (ADR-028).

#include "io/file_util.h"
#include "io/image/image_io.h"
#include "io/project/project.h"
#include "io/project/project_blobs.h"
#include "io/project/project_layout.h"
#include "io/project/project_source.h"
#include "io/project/zip_archive.h"
#include "paint/paint_persistence.h"
#include "platform/file_sync.h"

#include <system_error>

namespace cumadh::io {

namespace project {

namespace {

std::span<const uint8_t> textBytes(const std::string& text) {
    return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
}

class Writer {
  public:
    Writer(ZipWriter& zip, const ProjectControl& control, double totalSteps)
        : m_zip(zip), m_control(control), m_total(totalSteps > 0.0 ? totalSteps : 1.0) {}

    bool cancelled() const { return m_control.cancel != nullptr && m_control.cancel->load(); }

    bool blob(const std::string& name, const std::vector<uint8_t>& bytes) {
        return add(name, bytes, ZipMethod::Store);
    }
    bool json(const std::string& name, const json::Value& value) {
        const std::string text = json::write(value);
        return add(name, textBytes(text), ZipMethod::Deflate);
    }
    bool image(const std::string& name, const Image& image) {
        std::vector<uint8_t> bytes;
        if (std::string failed = encodeImage(name, image, bytes); !failed.empty()) {
            m_error = failed;
            return false;
        }
        return add(name, bytes, ZipMethod::Store); // PNG and EXR are compressed already
    }
    void step() {
        ++m_done;
        if (m_control.progress) {
            m_control.progress(std::min(1.0, m_done / m_total));
        }
    }
    std::string& error() { return m_error; }

  private:
    bool add(const std::string& name, std::span<const uint8_t> bytes, ZipMethod method) {
        if (cancelled()) {
            return false;
        }
        m_error = m_zip.add(name, bytes, method);
        return m_error.empty();
    }

    ZipWriter& m_zip;
    const ProjectControl& m_control;
    double m_total;
    double m_done = 0.0;
    std::string m_error;
};

// Writes the object's paint channels (live or copied) and returns their entries' names, or
// nothing on failure.
std::optional<json::Array> writePaint(Writer& out, std::size_t n, const ObjectSource& object) {
    json::Array channels;
    if (object.paint != nullptr) {
        for (const auto& [channel, stack] : object.paint->channels()) {
            const std::string file = paintChannelEntry(n, channel);
            if (!out.json(file, paint::channelToJson(stack))) {
                return std::nullopt;
            }
            for (const paint::PaintLayer& layer : stack.layers()) {
                std::optional<std::vector<paint::UdimImage>> images =
                    paint::layerToImages(stack, layer, out.error());
                if (!images) {
                    return std::nullopt;
                }
                for (const paint::UdimImage& image : *images) {
                    if (!out.image(paintImageEntry(n, stack, layer.id, image.udim), image.image)) {
                        return std::nullopt;
                    }
                }
            }
            channels.emplace_back(file);
            out.step();
        }
    }
    for (const PaintChannelCopy& copy : object.paintCopies) {
        if (!out.json(copy.entry, copy.metadata)) {
            return std::nullopt;
        }
        for (const PaintImageCopy& image : copy.images) {
            if (!out.image(image.entry, image.image)) {
                return std::nullopt;
            }
        }
        channels.emplace_back(copy.entry);
        out.step();
    }
    return channels;
}

// Writes one object's entries and returns its manifest entry (null on failure).
std::optional<json::Value> writeObject(Writer& out, std::size_t n, const ObjectSource& object) {
    const Mesh& base = *object.base;
    json::Object entry{
        {"name", *object.name},
        {"visible", object.visible},
        {"activeLevel", static_cast<double>(object.activeLevel)},
        {"base", baseEntry(n)},
    };
    if (!out.blob(baseEntry(n), encodeMeshBlob(base))) {
        return std::nullopt;
    }
    if (!base.freeze.empty()) {
        if (!out.blob(freezeEntry(n, 0), encodeMaskBlob(base.freeze))) {
            return std::nullopt;
        }
        entry.emplace_back("freeze", freezeEntry(n, 0));
    }
    // Format v2: the Auto UV controls that apply to the base (ADR-025). A mask sized for
    // another base (after Delete Lower Levels) is not saved: only undo could bring it back.
    json::Object controls;
    const std::size_t baseVertices = base.vertexCount();
    for (const auto& [name, mask] :
         {std::pair<const char*, const std::vector<float>*>{"protect", &object.uvControls->protect},
          {"attract", &object.uvControls->attract},
          {"seams", &object.uvControls->seams},
          {"density", &object.uvControls->density}}) {
        if (!maskApplies(*mask, baseVertices)) {
            continue;
        }
        if (!out.blob(uvControlEntry(n, name), encodeMaskBlob(*mask))) {
            return std::nullopt;
        }
        controls.emplace_back(name, uvControlEntry(n, name));
    }
    if (!controls.empty()) {
        entry.emplace_back("uvControls", std::move(controls));
    }
    out.step();

    json::Array levels;
    for (std::size_t k = 1; k <= object.levels.size(); ++k) {
        const LevelSource& level = object.levels[k - 1];
        json::Object levelEntry{
            {"level", static_cast<double>(k)},
            {"vertices", static_cast<double>(level.vertices)},
            {"detail", detailEntry(n, k)},
        };
        if (!out.blob(detailEntry(n, k), encodeOffsetsBlob(level.detail))) {
            return std::nullopt;
        }
        json::Array layers;
        for (const SculptLayer& layer : level.layers->layers) {
            const std::string file = layerEntry(n, k, layer.id);
            if (!out.blob(file, encodeOffsetsBlob(layer.offsets))) {
                return std::nullopt;
            }
            layers.emplace_back(json::Object{
                {"id", static_cast<double>(layer.id)},
                {"name", layer.name},
                {"opacity", double{layer.opacity}},
                {"visible", layer.visible},
                {"locked", layer.locked},
                {"file", file},
            });
        }
        levelEntry.emplace_back("nextLayerId", static_cast<double>(level.layers->nextId));
        levelEntry.emplace_back("layers", std::move(layers));
        if (!level.freeze.empty()) {
            if (!out.blob(freezeEntry(n, k), encodeMaskBlob(level.freeze))) {
                return std::nullopt;
            }
            levelEntry.emplace_back("freeze", freezeEntry(n, k));
        }
        if (!level.finals.empty()) {
            levelEntry.emplace_back("finalHash", positionsHash(level.finals));
        }
        levels.emplace_back(std::move(levelEntry));
        out.step();
    }
    entry.emplace_back("levels", std::move(levels));

    // Guide curves (ADR-026), only while they belong to this base (the source leaves a
    // stale set out).
    if (object.guides != nullptr) {
        if (!out.blob(guidesEntry(n), encodeGuidesBlob(*object.guides))) {
            return std::nullopt;
        }
        entry.emplace_back("guideCurves", json::Object{
                                              {"file", guidesEntry(n)},
                                              {"curves", static_cast<double>(object.guides->curves.size())},
                                              {"points", static_cast<double>(object.guides->pointCount())},
                                          });
    }
    if (object.material) {
        if (!out.json(materialEntry(n), materialToJson(*object.material))) {
            return std::nullopt;
        }
        entry.emplace_back("material", materialEntry(n));
    }
    std::optional<json::Array> channels = writePaint(out, n, object);
    if (!channels) {
        return std::nullopt;
    }
    if (!channels->empty()) {
        entry.emplace_back("paint", std::move(*channels));
    }
    return json::Value(std::move(entry));
}

} // namespace

ProjectSource viewOf(const ProjectSave& save) {
    ProjectSource source;
    source.settings = &save.settings;
    if (save.scene == nullptr) {
        return source;
    }
    const Scene& scene = *save.scene;
    for (std::size_t n = 0; n < scene.objects.size(); ++n) {
        const SceneObject& object = scene.objects[n];
        const MultiresMesh& mesh = object.mesh;
        ObjectSource view;
        view.name = &object.name;
        view.visible = object.visible;
        view.activeLevel = mesh.activeLevel();
        view.base = &mesh.base();
        view.uvControls = &object.uvControls;
        if (!object.guides.empty() && object.guides.matches(mesh.base())) {
            view.guides = &object.guides;
        }
        for (std::size_t k = 1; k < mesh.levelCount(); ++k) {
            const MultiresLevel& level = mesh.levelData(k);
            LevelSource levelView;
            levelView.vertices = level.mesh->vertexCount();
            levelView.detail = level.detail;
            levelView.layers = &level.layers;
            levelView.freeze = level.mesh->freeze;
            if (mesh.isCurrent(k)) {
                levelView.finals = level.mesh->positions;
            }
            view.levels.push_back(levelView);
        }
        view.material = n < save.settings.materials.size() ? save.settings.materials[n] : std::nullopt;
        view.paint = n < save.paint.size() ? save.paint[n] : nullptr;
        source.objects.push_back(std::move(view));
    }
    return source;
}

ProjectSaveResult writeProject(const std::filesystem::path& path, const ProjectSource& source,
                               const ProjectControl& control) {
    ProjectSaveResult result;
    double steps = 2.0;
    for (const ObjectSource& object : source.objects) {
        steps +=
            1.0 + static_cast<double>(object.levels.size()) + static_cast<double>(object.paintCopies.size());
        if (object.paint != nullptr) {
            steps += static_cast<double>(object.paint->channels().size());
        }
    }

    std::filesystem::path temporary = path;
    temporary += ".tmp";
    ZipWriter zip;
    Writer out(zip, control, steps);
    const auto abandon = [&](std::string error) {
        zip.close(); // releases the file so it can be removed
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        result.cancelled = out.cancelled();
        result.error = result.cancelled ? std::string{} : std::move(error);
        return result;
    };
    if (std::string failed = zip.open(temporary); !failed.empty()) {
        result.error = failed;
        return result;
    }

    json::Array objects;
    for (std::size_t n = 0; n < source.objects.size(); ++n) {
        std::optional<json::Value> entry = writeObject(out, n, source.objects[n]);
        if (!entry) {
            return abandon(out.error());
        }
        objects.push_back(std::move(*entry));
    }

    const ProjectSettings& settings = *source.settings;
    json::Object manifest{
        {"format", std::string(kFormatName)},
        {"version", kProjectFormatVersion},
        {"objects", std::move(objects)},
    };
    if (settings.lights) {
        if (!out.json(std::string(kLightsEntry), lightRigToJson(*settings.lights))) {
            return abandon(out.error());
        }
        manifest.emplace_back("lights", std::string(kLightsEntry));
    }
    if (settings.camera) {
        manifest.emplace_back("camera", cameraToJson(*settings.camera));
    }
    json::Array bookmarks;
    for (int slot = 1; slot <= CameraBookmarks::kCount; ++slot) {
        if (const std::optional<Camera> camera = settings.bookmarks.recall(slot)) {
            bookmarks.emplace_back(json::Object{{"slot", slot}, {"camera", cameraToJson(*camera)}});
        }
    }
    manifest.emplace_back("bookmarks", std::move(bookmarks));
    out.step();
    if (!out.json(std::string(kManifestEntry), manifest)) {
        return abandon(out.error());
    }
    if (std::string failed = zip.close(); !failed.empty()) {
        return abandon(failed);
    }
    // The data reaches the disk before the rename makes it the file: a crash of the OS soon
    // after could otherwise leave a renamed file with unwritten blocks (review F1).
    if (std::string failed = platform::flushFileToDisk(temporary); !failed.empty()) {
        return abandon("cannot save " + detail::displayPath(path) + ": " + failed);
    }
    out.step();

    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        result.error = "cannot save " + detail::displayPath(path) + ": " + ec.message();
    }
    return result;
}

} // namespace project

ProjectSaveResult saveProject(const std::filesystem::path& path, const ProjectSave& project,
                              const ProjectControl& control) {
    if (project.scene == nullptr) {
        ProjectSaveResult result;
        result.error = "cannot save " + detail::displayPath(path) + ": there is no scene";
        return result;
    }
    return project::writeProject(path, project::viewOf(project), control);
}

} // namespace cumadh::io
