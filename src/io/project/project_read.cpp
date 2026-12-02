// Reading a .cumadh project (project.h, ADR-020).

#include "core/json/format_name.h"
#include "core/math/parallel_for.h"
#include "io/file_util.h"
#include "io/image/image_io.h"
#include "io/project/project.h"
#include "io/project/project_blobs.h"
#include "io/project/project_layout.h"
#include "io/project/project_migrate.h"
#include "io/project/zip_archive.h"
#include "paint/paint_persistence.h"

#include <set>
#include <string>

namespace cumadh::io {

namespace {

using namespace project;

// What a blob entry holds, for sizing it before it is read.
enum class BlobKind { Mesh, Offsets, Mask };

std::string gigabytes(uint64_t bytes) {
    // Tenths of a gigabyte in integers: no locale can turn the point into a comma.
    const uint64_t tenths = (bytes * 10 + (uint64_t{1} << 29)) >> 30;
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " GB";
}

// Reads entries named by the manifest and reports what went wrong with which entry. Keeps
// the open's memory account (ProjectControl::budget): what the objects read so far hold,
// checked with each entry's and each level build's peak on top.
class Reader {
  public:
    Reader(const ZipReader& zip, const ProjectControl& control) : m_zip(zip), m_control(control) {}

    bool cancelled() const { return m_control.cancel != nullptr && m_control.cancel->load(); }

    // Whether `peak` more bytes fit on top of what is held; if not, sets the refusal
    // naming `what` needs them.
    bool fits(uint64_t peak, const std::string& what) {
        const uint64_t limit = m_control.budget.cpuBytes;
        if (limit != 0 && (peak > limit || m_held > limit - peak)) {
            error = "it needs about " + gigabytes(m_held + peak) + " of memory to open (" + what +
                    "), more than this machine allows (" + gigabytes(limit) +
                    ": Cumadh's memory budget, multires/memoryBudgetMiB in preferences.ini)";
            return false;
        }
        return true;
    }
    bool fitsGpu(uint64_t bytes, const std::string& what) {
        const uint64_t limit = m_control.budget.gpuBytes;
        if (limit != 0 && bytes > limit) {
            error = "showing " + what + " needs about " + gigabytes(bytes) +
                    " of GPU memory, more than this machine allows (" + gigabytes(limit) + ")";
            return false;
        }
        return true;
    }
    // Memory the open keeps from here on (a level, a base mesh, a paint layer's tiles).
    void hold(uint64_t bytes) { m_held += bytes; }

    std::optional<std::vector<uint8_t>> entry(const std::string& name, uint64_t maxBytes) {
        if (cancelled()) {
            return std::nullopt;
        }
        const std::optional<uint64_t> recorded = m_zip.size(name);
        if (recorded && *recorded <= maxBytes && !fits(*recorded, name)) {
            return std::nullopt;
        }
        return m_zip.read(name, maxBytes, error);
    }
    std::optional<json::Value> json(const std::string& name) {
        std::optional<std::vector<uint8_t>> bytes = entry(name, kMaxJsonBytes);
        if (!bytes) {
            return std::nullopt;
        }
        const std::string_view text(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        std::string parseError;
        std::optional<json::Value> value = json::parse(text, parseError);
        if (!value) {
            error = name + ": " + parseError;
        }
        return value;
    }
    // A blob entry named by `key` of `object`, decoded by `decode(bytes, error)`. Its size
    // comes from `count` (the vertices the manifest or the mesh says it holds) and the
    // blob's own head, never from the archive alone (M4 review F1).
    template <typename Decode>
    auto blob(const json::Value& object, std::string_view key, BlobKind kind, std::size_t count,
              Decode&& decode) -> decltype(decode(std::span<const uint8_t>{}, std::declval<std::string&>())) {
        const std::optional<std::string> name = stringField(object, key, error);
        if (!name || cancelled()) {
            return std::nullopt;
        }
        const std::optional<uint64_t> size = blobBytes(*name, kind, count);
        if (!size) {
            return std::nullopt;
        }
        return blobOfSize(*name, *size, std::forward<Decode>(decode));
    }
    // A blob entry `name` of exactly `size` bytes (what the manifest's counts call for),
    // decoded by `decode(bytes, error)`.
    template <typename Decode>
    auto blobOfSize(const std::string& name, uint64_t size, Decode&& decode)
        -> decltype(decode(std::span<const uint8_t>{}, std::declval<std::string&>())) {
        if (cancelled() || !fits(size, name)) {
            return std::nullopt;
        }
        if (size > kMaxBlobBytes) {
            error = name + " would be " + std::to_string(size) + " bytes, more than such an entry can hold";
            return std::nullopt;
        }
        std::optional<std::vector<uint8_t>> bytes = m_zip.readExact(name, size, error);
        if (!bytes) {
            return std::nullopt;
        }
        std::string decodeError;
        auto value = decode(std::span<const uint8_t>(*bytes), decodeError);
        if (!value) {
            error = name + ": " + decodeError;
        }
        return value;
    }
    void setSteps(double total) { m_total = total > 0.0 ? total : 1.0; }
    void step() {
        ++m_done;
        if (m_control.progress) {
            m_control.progress(std::min(1.0, m_done / m_total));
        }
    }

    std::string error;
    std::vector<std::string> warnings;

  private:
    std::optional<uint64_t> blobBytes(const std::string& name, BlobKind kind, std::size_t count) {
        if (kind == BlobKind::Mask) {
            return maskBlobBytes(count);
        }
        const std::size_t headBytes = kind == BlobKind::Mesh ? kMeshHeadBytes : kOffsetsHeadBytes;
        const std::optional<std::vector<uint8_t>> head = m_zip.readPrefix(name, headBytes, error);
        if (!head) {
            return std::nullopt;
        }
        std::string why;
        const std::optional<uint64_t> size =
            kind == BlobKind::Mesh ? meshBlobBytes(*head, why) : offsetsBlobBytes(*head, count, why);
        if (!size) {
            error = name + ": " + why;
        }
        return size;
    }

    const ZipReader& m_zip;
    const ProjectControl& m_control;
    double m_total = 1.0;
    double m_done = 0.0;
    uint64_t m_held = 0;
};

// Checks, from the manifest's counts alone and before anything is built, that the
// object's levels can be rebuilt within the budget (M4 review B1: a 2 kB file listing
// thirteen levels of one quad asked for 12 GB). Catmull-Clark predicts each level's counts
// exactly (memory_estimate.h), so a level whose listed vertex count differs is refused
// here too, and so is a level past 32-bit vertex indices. On success the levels' RAM is
// held in the account.
bool planLevels(Reader& in, const std::string& name, const json::Value& levels, std::size_t active,
                const MultiresMesh& mesh) {
    LevelCounts counts = mesh.counts(0);
    uint64_t kept = 0; // the levels above the base
    for (std::size_t k = 1; k <= levels.asArray().size(); ++k) {
        const LevelCounts next = refinedCounts(counts);
        const std::string what = "level " + std::to_string(k) + " of \"" + name + "\"";
        if (next.vertices > 0xffffffffu || next.corners > 0xffffffffu) {
            in.error = what + " would have more vertices than Cumadh can index";
            return false;
        }
        const json::Value& entry = levels.asArray()[k - 1];
        const json::Value* listed = entry.isObject() ? entry.find("vertices") : nullptr;
        if (listed != nullptr && listed->isNumber() &&
            listed->asNumber() != static_cast<double>(next.vertices)) {
            in.error = "level " + std::to_string(k) + " has " + std::to_string(next.vertices) +
                       " vertices where the file says " + json::write(*listed);
            return false;
        }
        // The peak while level k is built: the levels so far, the new one (with its BVH
        // if it is the one shown) and the build's transient memory.
        const uint64_t bvh = k == active ? levelBvhBytes(next) : 0;
        if (!in.fits(kept + levelCpuBytes(next, false) + bvh + buildTransientBytes(counts), what) ||
            (k == active && !in.fitsGpu(levelGpuBytes(next), what))) {
            return false;
        }
        kept += levelCpuBytes(next, false);
        counts = next;
    }
    in.hold(kept);
    return true;
}

bool readLayers(Reader& in, const json::Value& entry, std::size_t vertices, LayerStack& stack) {
    const std::optional<uint64_t> nextId = countField(entry, "nextLayerId", 0xffffffffu, in.error);
    const json::Value* layers = nextId ? member(entry, "layers", in.error) : nullptr;
    if (layers == nullptr) {
        return false;
    }
    if (!layers->isArray() || *nextId < 1) {
        in.error = "\"layers\" must be a list and \"nextLayerId\" at least 1";
        return false;
    }
    stack.nextId = static_cast<uint32_t>(*nextId);
    std::set<uint32_t> ids;
    for (const json::Value& layerEntry : layers->asArray()) {
        if (!layerEntry.isObject()) {
            in.error = "a sculpt layer must be an object";
            return false;
        }
        SculptLayer layer;
        const std::optional<uint64_t> id = countField(layerEntry, "id", 0xfffffffeu, in.error);
        const std::optional<std::string> name = id ? stringField(layerEntry, "name", in.error) : std::nullopt;
        const std::optional<float> opacity =
            name ? floatField(layerEntry, "opacity", in.error) : std::nullopt;
        const std::optional<bool> visible =
            opacity ? boolField(layerEntry, "visible", in.error) : std::nullopt;
        const std::optional<bool> locked = visible ? boolField(layerEntry, "locked", in.error) : std::nullopt;
        if (!locked) {
            return false;
        }
        if (*id < 1 || *id >= stack.nextId || !ids.insert(static_cast<uint32_t>(*id)).second ||
            !(*opacity >= -1.0f && *opacity <= 1.0f)) {
            in.error = "a sculpt layer's id or opacity is out of range";
            return false;
        }
        std::optional<SparseOffsets> offsets =
            in.blob(layerEntry, "file", BlobKind::Offsets, vertices, [&](auto bytes, std::string& error) {
                return decodeOffsetsSparse(bytes, vertices, error);
            });
        if (!offsets) {
            return false;
        }
        layer.id = static_cast<uint32_t>(*id);
        layer.name = *name;
        layer.opacity = *opacity;
        layer.visible = *visible;
        layer.locked = *locked;
        layer.offsets = std::move(*offsets);
        stack.layers.push_back(std::move(layer));
    }
    return true;
}

// Rebuilds level `k` from the level below and puts back what the manifest stores.
bool readLevel(Reader& in, const json::Value& entry, std::size_t k, MultiresMesh& mesh) {
    if (!entry.isObject()) {
        in.error = "a level must be an object";
        return false;
    }
    const std::optional<uint64_t> index = countField(entry, "level", 64, in.error);
    const std::optional<uint64_t> vertices =
        index ? countField(entry, "vertices", 0xffffffffu, in.error) : std::nullopt;
    if (!vertices) {
        return false;
    }
    if (*index != k) {
        in.error = "the levels are not listed in order";
        return false;
    }
    LevelBuild build = mesh.buildNextLevel(false);
    if (!build.level) {
        in.error = "level " + std::to_string(k) + " cannot be rebuilt: " + build.error;
        return false;
    }
    MultiresLevel& level = *build.level;
    const std::size_t count = level.mesh->vertexCount();
    if (count != *vertices) {
        in.error = "level " + std::to_string(k) + " has " + std::to_string(count) +
                   " vertices where the file says " + std::to_string(*vertices);
        return false;
    }
    std::optional<std::vector<Vec3>> detail =
        in.blob(entry, "detail", BlobKind::Offsets, count,
                [&](auto bytes, std::string& error) { return decodeOffsetsDense(bytes, count, error); });
    if (!detail || !readLayers(in, entry, count, level.layers)) {
        return false;
    }
    level.detail = std::move(*detail);
    // Building carried the mask below up (ADR-014); the level's own is what was saved.
    level.mesh->freeze.clear();
    if (entry.find("freeze") != nullptr) {
        std::optional<std::vector<float>> mask =
            in.blob(entry, "freeze", BlobKind::Mask, count,
                    [&](auto bytes, std::string& error) { return decodeMaskBlob(bytes, count, error); });
        if (!mask) {
            return false;
        }
        level.mesh->freeze = std::move(*mask);
    }
    // The final positions from the stored state, as every rebuild computes them (ADR-010).
    std::vector<Vec3>& positions = level.mesh->positions;
    parallelFor(count, 1 << 16, [&](std::size_t begin, std::size_t end) {
        for (std::size_t v = begin; v < end; ++v) {
            positions[v] = levelFinal(level, static_cast<uint32_t>(v));
        }
    });
    if (const json::Value* hash = entry.find("finalHash"); hash != nullptr && hash->isString()) {
        if (hash->asString() != positionsHash(positions)) {
            in.warnings.push_back("level " + std::to_string(k) +
                                  " was rebuilt with final positions that differ in their last bits from the "
                                  "saved ones (a different subdivision build)");
        }
    }
    mesh.commitLevel(std::move(level));
    std::string error;
    if (!mesh.updateThrough(k, &error)) {
        in.error = "level " + std::to_string(k) + " cannot be rebuilt: " + error;
        return false;
    }
    in.step();
    return true;
}

// An object's guide curves (ADR-026; an optional entry, so files without it read as before):
// the blob's size follows from the manifest's counts, and the points must lie on the base
// they were drawn on. A set drawn on another base (Cumadh writes none) is dropped with a warning.
bool readGuides(Reader& in, const std::string& name, const json::Value& entry, SceneObject& object) {
    constexpr uint64_t kMostCurves = uint64_t{1} << 20;
    constexpr uint64_t kMostPoints = uint64_t{1} << 26;
    if (!entry.isObject()) {
        in.error = "\"guideCurves\" must be an object";
        return false;
    }
    const std::optional<uint64_t> curves = countField(entry, "curves", kMostCurves, in.error);
    const std::optional<uint64_t> points =
        curves ? countField(entry, "points", kMostPoints, in.error) : std::nullopt;
    const std::optional<std::string> file = points ? stringField(entry, "file", in.error) : std::nullopt;
    if (!file) {
        return false;
    }
    if (*curves < 1 || *points < 2 * *curves) {
        in.error = "\"guideCurves\" must hold at least one curve of at least two points";
        return false;
    }
    const uint64_t bytes = guidesBlobBytes(*curves, *points);
    std::optional<GuideCurves> guides = in.blobOfSize(*file, bytes, [&](auto blob, std::string& error) {
        return decodeGuidesBlob(blob, *curves, *points, error);
    });
    if (!guides) {
        return false;
    }
    const Mesh& base = object.mesh.base();
    if (guides->baseTopology != topologyHash(base)) {
        in.warnings.push_back("the guide curves of \"" + name +
                              "\" belong to another base mesh and were left out");
        return true;
    }
    for (const GuideCurve& curve : guides->curves) {
        for (const SurfaceAnchor& point : curve.points) {
            if (point.face >= base.faceCount() || point.corner >= base.faces[point.face].cornerCount) {
                in.error = *file + ": a guide curve point names a face corner the base does not have";
                return false;
            }
        }
    }
    in.hold(bytes);
    object.guides = std::move(*guides);
    return true;
}

std::unique_ptr<paint::PaintDocument> readPaint(Reader& in, std::size_t n, const json::Value& channels) {
    if (!channels.isArray()) {
        in.error = "\"paint\" must be a list";
        return nullptr;
    }
    auto document = std::make_unique<paint::PaintDocument>();
    for (const json::Value& file : channels.asArray()) {
        if (!file.isString()) {
            in.error = "\"paint\" must list entry names";
            return nullptr;
        }
        std::optional<json::Value> metadata = in.json(file.asString());
        if (!metadata) {
            return nullptr;
        }
        std::string error;
        std::optional<paint::ChannelStack> parsed = paint::channelFromJson(*metadata, error);
        if (!parsed) {
            in.error = file.asString() + ": " + error;
            return nullptr;
        }
        paint::ChannelStack* stack =
            document->addChannel(parsed->channel(), parsed->side(), parsed->format());
        if (stack == nullptr) {
            in.error = file.asString() + ": the channel is listed twice";
            return nullptr;
        }
        std::vector<uint32_t> ids;
        for (const paint::PaintLayer& layer : parsed->layers()) {
            ids.push_back(layer.id);
        }
        // An image holds side x side texels of the stack's format; its file is no larger than
        // that plus the encoder's overhead (PNG and EXR store incompressible data with a few
        // bytes a row), so the entry is capped from the channel, not from the archive.
        const paint::TextureFormat& format = parsed->format();
        const auto side = static_cast<uint64_t>(parsed->side());
        const uint64_t imageBytes =
            side * side * static_cast<uint64_t>(format.channels) * bytesPerSample(format.type);
        const uint64_t mostEntryBytes = imageBytes + imageBytes / 8 + (uint64_t{1} << 20);
        for (std::size_t index = 0; index < ids.size(); ++index) {
            paint::PaintLayer& layer = *parsed->layer(ids[index]);
            std::vector<paint::UdimImage> images;
            for (int udim : paint::layerUdims(*metadata, layer.id)) {
                const std::string name = paintImageEntry(n, *parsed, layer.id, udim);
                // The decoded image and the layer's tiles made from it.
                if (!in.fits(2 * imageBytes, name)) {
                    return nullptr;
                }
                std::optional<std::vector<uint8_t>> bytes = in.entry(name, mostEntryBytes);
                if (!bytes) {
                    return nullptr;
                }
                ImageReadResult image =
                    decodeImage(name, *bytes, ImageExtent{parsed->side(), parsed->side()});
                if (!image.ok()) {
                    in.error = file.asString() + ": " + image.error;
                    return nullptr;
                }
                images.push_back({udim, std::move(image.image)});
                in.hold(imageBytes);
            }
            if (!paint::layerFromImages(layer.texels, images, error)) {
                in.error = file.asString() + ": " + error;
                return nullptr;
            }
            if (!stack->insertLayer(std::move(layer), index)) {
                in.error = file.asString() + ": a layer id is listed twice";
                return nullptr;
            }
        }
        stack->setNextLayerId(parsed->nextLayerId());
        stack->recompositeAll();
        in.step();
    }
    return document;
}

bool readObject(Reader& in, std::size_t n, const json::Value& entry, ProjectLoad& project) {
    if (!entry.isObject()) {
        in.error = "an object must be an object";
        return false;
    }
    const std::optional<std::string> name = stringField(entry, "name", in.error);
    const std::optional<bool> visible = name ? boolField(entry, "visible", in.error) : std::nullopt;
    const std::optional<uint64_t> active =
        visible ? countField(entry, "activeLevel", 64, in.error) : std::nullopt;
    const json::Value* levels = active ? member(entry, "levels", in.error) : nullptr;
    if (levels == nullptr) {
        return false;
    }
    if (!levels->isArray() || *active > levels->asArray().size()) {
        in.error = "\"levels\" must be a list holding the active level";
        return false;
    }
    std::optional<Mesh> base = in.blob(entry, "base", BlobKind::Mesh, 0, decodeMeshBlob);
    if (!base) {
        return false;
    }
    in.hold(levelCpuBytes(
        LevelCounts{base->positions.size(), 0, base->faces.size(), base->corners.size(), !base->uvs.empty()},
        true));
    if (entry.find("freeze") != nullptr) {
        const std::size_t count = base->vertexCount();
        std::optional<std::vector<float>> mask =
            in.blob(entry, "freeze", BlobKind::Mask, count,
                    [&](auto bytes, std::string& error) { return decodeMaskBlob(bytes, count, error); });
        if (!mask) {
            return false;
        }
        base->freeze = std::move(*mask);
    }
    // Format v2: the Auto UV controls (ADR-025); a v1 file has none.
    UvControls controls;
    if (const json::Value* uvControls = entry.find("uvControls"); uvControls != nullptr) {
        if (!uvControls->isObject()) {
            in.error = "\"uvControls\" must be an object";
            return false;
        }
        const std::size_t count = base->vertexCount();
        for (const auto& [key, mask] :
             {std::pair<const char*, std::vector<float>*>{"protect", &controls.protect},
              {"attract", &controls.attract},
              {"seams", &controls.seams},
              {"density", &controls.density}}) {
            if (uvControls->find(key) == nullptr) {
                continue;
            }
            std::optional<std::vector<float>> values =
                in.blob(*uvControls, key, BlobKind::Mask, count,
                        [&](auto bytes, std::string& error) { return decodeMaskBlob(bytes, count, error); });
            if (!values) {
                return false;
            }
            in.hold(values->size() * sizeof(float)); // kept with the object, as its guide curves are
            *mask = std::move(*values);
        }
    }
    MultiresMesh mesh(std::move(*base));
    if (!planLevels(in, *name, *levels, static_cast<std::size_t>(*active), mesh)) {
        return false;
    }
    in.step();
    for (std::size_t k = 1; k <= levels->asArray().size(); ++k) {
        if (!readLevel(in, levels->asArray()[k - 1], k, mesh)) {
            return false;
        }
    }
    std::string error;
    if (!mesh.setActiveLevel(*active, &error)) {
        in.error = "the active level cannot be shown: " + error;
        return false;
    }
    project.scene.objects.push_back(SceneObject{*name, std::move(mesh), *visible});
    project.scene.objects.back().uvControls = std::move(controls);
    if (const json::Value* guides = entry.find("guideCurves"); guides != nullptr) {
        if (!readGuides(in, *name, *guides, project.scene.objects.back())) {
            return false;
        }
    }

    std::optional<Material> material;
    if (entry.find("material") != nullptr) {
        const std::optional<std::string> file = stringField(entry, "material", in.error);
        std::optional<json::Value> document = file ? in.json(*file) : std::nullopt;
        if (!document) {
            return false;
        }
        material = materialFromJson(*document, error);
        if (!material) {
            in.error = *file + ": " + error;
            return false;
        }
    }
    project.settings.materials.push_back(std::move(material));
    std::unique_ptr<paint::PaintDocument> paint;
    if (const json::Value* channels = entry.find("paint"); channels != nullptr) {
        paint = readPaint(in, n, *channels);
        if (!paint) {
            return false;
        }
    }
    project.paint.push_back(std::move(paint));
    return true;
}

bool readManifest(Reader& in, const json::Value& manifest, ProjectLoad& project) {
    const json::Value* objects = member(manifest, "objects", in.error);
    if (objects == nullptr) {
        return false;
    }
    if (!objects->isArray()) {
        in.error = "\"objects\" must be a list";
        return false;
    }
    double steps = 1.0;
    for (const json::Value& entry : objects->asArray()) {
        const json::Value* levels = entry.find("levels");
        const json::Value* paint = entry.find("paint");
        steps +=
            1.0 +
            (levels != nullptr && levels->isArray() ? static_cast<double>(levels->asArray().size()) : 0.0) +
            (paint != nullptr && paint->isArray() ? static_cast<double>(paint->asArray().size()) : 0.0);
    }
    in.setSteps(steps);
    std::set<std::string> names;
    for (std::size_t n = 0; n < objects->asArray().size(); ++n) {
        if (!readObject(in, n, objects->asArray()[n], project)) {
            return false;
        }
        if (!names.insert(project.scene.objects.back().name).second) {
            in.error = "two objects are called \"" + project.scene.objects.back().name + "\"";
            return false;
        }
    }
    if (manifest.find("lights") != nullptr) {
        const std::optional<std::string> file = stringField(manifest, "lights", in.error);
        std::optional<json::Value> document = file ? in.json(*file) : std::nullopt;
        if (!document) {
            return false;
        }
        std::string error;
        project.settings.lights = lightRigFromJson(*document, error);
        if (!project.settings.lights) {
            in.error = *file + ": " + error;
            return false;
        }
    }
    if (const json::Value* camera = manifest.find("camera"); camera != nullptr) {
        project.settings.camera = cameraFromJson(*camera, in.error);
        if (!project.settings.camera) {
            return false;
        }
    }
    if (const json::Value* bookmarks = manifest.find("bookmarks"); bookmarks != nullptr) {
        if (!bookmarks->isArray()) {
            in.error = "\"bookmarks\" must be a list";
            return false;
        }
        for (const json::Value& bookmark : bookmarks->asArray()) {
            const std::optional<uint64_t> slot =
                bookmark.isObject() ? countField(bookmark, "slot", CameraBookmarks::kCount, in.error)
                                    : std::nullopt;
            const json::Value* camera = slot ? member(bookmark, "camera", in.error) : nullptr;
            const std::optional<Camera> stored =
                camera != nullptr ? cameraFromJson(*camera, in.error) : std::nullopt;
            if (!stored || !CameraBookmarks::valid(static_cast<int>(*slot))) {
                if (in.error.empty()) {
                    in.error = "a camera bookmark is invalid";
                }
                return false;
            }
            project.settings.bookmarks.store(static_cast<int>(*slot), *stored);
        }
    }
    in.step();
    return true;
}

} // namespace

ProjectReadResult loadProject(const std::filesystem::path& path, const ProjectControl& control) {
    ProjectReadResult result;
    const std::string shown = detail::displayPath(path);
    ZipReader zip;
    if (std::string failed = zip.open(path); !failed.empty()) {
        result.error = failed;
        return result;
    }
    Reader in(zip, control);
    const auto fail = [&]() {
        result.cancelled = in.cancelled();
        result.error = result.cancelled ? std::string{} : "cannot open " + shown + ": " + in.error;
        return std::move(result);
    };
    if (!zip.contains(kManifestEntry)) {
        in.error = "it is not a Cumadh project (it has no manifest.json)";
        return fail();
    }
    std::optional<json::Value> manifest = in.json(std::string(kManifestEntry));
    if (!manifest) {
        return fail();
    }
    const json::Value* format = manifest->find("format");
    if (!manifest->isObject() || format == nullptr || !format->isString() ||
        !json::isFormatName(format->asString(), kFormatName)) {
        in.error = "it is not a Cumadh project (\"format\" must be \"cumadh-project\")";
        return fail();
    }
    const std::optional<uint64_t> version = countField(*manifest, "version", 1u << 30, in.error);
    if (!version) {
        return fail();
    }
    if (*version > static_cast<uint64_t>(kProjectFormatVersion)) {
        in.error = "it was written by a newer version of Cumadh (project format " + std::to_string(*version) +
                   "; this version reads formats up to " + std::to_string(kProjectFormatVersion) +
                   "). Update Cumadh to open it.";
        return fail();
    }
    if (*version < 1) {
        in.error = "its project format version is 0, which no Cumadh writes";
        return fail();
    }
    // An older file's manifest is upgraded to the current format first, step by step
    // (project_migrate.h, ADR-028), so the rest of the reader knows one format (PRD D11).
    if (!migrateManifest(*manifest, static_cast<int>(*version), in.error)) {
        return fail();
    }
    ProjectLoad project;
    project.formatVersion = static_cast<int>(*version);
    if (!readManifest(in, *manifest, project)) {
        return fail();
    }
    project.warnings = std::move(in.warnings);
    result.project = std::move(project);
    return result;
}

} // namespace cumadh::io
