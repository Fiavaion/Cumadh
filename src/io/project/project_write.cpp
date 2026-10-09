// Writing a .cre project (project.h, ADR-020).

#include "io/file_util.h"
#include "io/image/image_io.h"
#include "io/project/project.h"
#include "io/project/project_blobs.h"
#include "io/project/project_layout.h"
#include "io/project/zip_archive.h"
#include "paint/paint_persistence.h"

#include <system_error>

namespace cre::io {

namespace {

using namespace project;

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

// Writes one object's entries and returns its manifest entry (null on failure).
std::optional<json::Value> writeObject(Writer& out, std::size_t n, const SceneObject& object,
                                       const std::optional<Material>& material,
                                       const paint::PaintDocument* paint) {
    const MultiresMesh& mesh = object.mesh;
    json::Object entry{
        {"name", object.name},
        {"visible", object.visible},
        {"activeLevel", static_cast<double>(mesh.activeLevel())},
        {"base", baseEntry(n)},
    };
    if (!out.blob(baseEntry(n), encodeMeshBlob(mesh.base()))) {
        return std::nullopt;
    }
    if (!mesh.base().freeze.empty()) {
        if (!out.blob(freezeEntry(n, 0), encodeMaskBlob(mesh.base().freeze))) {
            return std::nullopt;
        }
        entry.emplace_back("freeze", freezeEntry(n, 0));
    }
    // Format v2: the Auto UV controls that apply to the base (ADR-025). A mask sized for
    // another base (after Delete Lower Levels) is not saved: only undo could bring it back.
    json::Object controls;
    const std::size_t baseVertices = mesh.base().vertexCount();
    for (const auto& [name, mask] :
         {std::pair<const char*, const std::vector<float>*>{"protect", &object.uvControls.protect},
          {"attract", &object.uvControls.attract},
          {"seams", &object.uvControls.seams}}) {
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
    for (std::size_t k = 1; k < mesh.levelCount(); ++k) {
        const MultiresLevel& level = mesh.levelData(k);
        json::Object levelEntry{
            {"level", static_cast<double>(k)},
            {"vertices", static_cast<double>(level.mesh->vertexCount())},
            {"detail", detailEntry(n, k)},
        };
        if (!out.blob(detailEntry(n, k), encodeOffsetsBlob(level.detail))) {
            return std::nullopt;
        }
        json::Array layers;
        for (const SculptLayer& layer : level.layers.layers) {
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
        levelEntry.emplace_back("nextLayerId", static_cast<double>(level.layers.nextId));
        levelEntry.emplace_back("layers", std::move(layers));
        if (!level.mesh->freeze.empty()) {
            if (!out.blob(freezeEntry(n, k), encodeMaskBlob(level.mesh->freeze))) {
                return std::nullopt;
            }
            levelEntry.emplace_back("freeze", freezeEntry(n, k));
        }
        if (mesh.isCurrent(k)) {
            levelEntry.emplace_back("finalHash", positionsHash(level.mesh->positions));
        }
        levels.emplace_back(std::move(levelEntry));
        out.step();
    }
    entry.emplace_back("levels", std::move(levels));

    // Guide curves (ADR-026), only while they belong to this base (a stale set means nothing).
    if (!object.guides.empty() && object.guides.matches(mesh.base())) {
        if (!out.blob(guidesEntry(n), encodeGuidesBlob(object.guides))) {
            return std::nullopt;
        }
        entry.emplace_back("guideCurves", json::Object{
                                              {"file", guidesEntry(n)},
                                              {"curves", static_cast<double>(object.guides.curves.size())},
                                              {"points", static_cast<double>(object.guides.pointCount())},
                                          });
    }
    if (material) {
        if (!out.json(materialEntry(n), materialToJson(*material))) {
            return std::nullopt;
        }
        entry.emplace_back("material", materialEntry(n));
    }
    if (paint != nullptr && !paint->channels().empty()) {
        json::Array channels;
        for (const auto& [channel, stack] : paint->channels()) {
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
        entry.emplace_back("paint", std::move(channels));
    }
    return json::Value(std::move(entry));
}

} // namespace

ProjectSaveResult saveProject(const std::filesystem::path& path, const ProjectSave& project,
                              const ProjectControl& control) {
    ProjectSaveResult result;
    if (project.scene == nullptr) {
        result.error = "cannot save " + detail::displayPath(path) + ": there is no scene";
        return result;
    }
    const Scene& scene = *project.scene;
    double steps = 2.0;
    for (std::size_t n = 0; n < scene.objects.size(); ++n) {
        steps += static_cast<double>(scene.objects[n].mesh.levelCount());
        if (n < project.paint.size() && project.paint[n] != nullptr) {
            steps += static_cast<double>(project.paint[n]->channels().size());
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
    for (std::size_t n = 0; n < scene.objects.size(); ++n) {
        const std::optional<Material> material =
            n < project.settings.materials.size() ? project.settings.materials[n] : std::nullopt;
        const paint::PaintDocument* paint = n < project.paint.size() ? project.paint[n] : nullptr;
        std::optional<json::Value> entry = writeObject(out, n, scene.objects[n], material, paint);
        if (!entry) {
            return abandon(out.error());
        }
        objects.push_back(std::move(*entry));
    }

    json::Object manifest{
        {"format", std::string(kFormatName)},
        {"version", kProjectFormatVersion},
        {"objects", std::move(objects)},
    };
    if (project.settings.lights) {
        if (!out.json(std::string(kLightsEntry), lightRigToJson(*project.settings.lights))) {
            return abandon(out.error());
        }
        manifest.emplace_back("lights", std::string(kLightsEntry));
    }
    if (project.settings.camera) {
        manifest.emplace_back("camera", cameraToJson(*project.settings.camera));
    }
    json::Array bookmarks;
    for (int slot = 1; slot <= CameraBookmarks::kCount; ++slot) {
        if (const std::optional<Camera> camera = project.settings.bookmarks.recall(slot)) {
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

} // namespace cre::io
