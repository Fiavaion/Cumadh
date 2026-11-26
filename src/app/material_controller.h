#pragma once

// The objects' materials (MUDBOX_PARITY §9 channels, §10 "Lit (PBR)"; PRD M4 "Materials:
// Mudbox-style material panel"; ADR-018).
//
// Every scene object has a Material (core/material/material.h), the default one until it is
// changed; a new scene starts them all on it. The material panel edits the current object's
// (the Objects panel's current row). Each change becomes a render::MaterialBinding for the
// viewport: the material with the images of its channels' textures, read with io/image
// (a "<UDIM>" path reads every tile of the set, io/image/udim.h; a plain file is tile
// 1001). Files are read on a worker thread (an 8 k UDIM set takes seconds): until they are
// in, the channel shows its constant, then the binding is made again with them; loading()
// is true meanwhile. Images are kept by path, so a second material, or the same one
// changed, does not read a file again; reloadTextures() reads them all again (after they
// were edited elsewhere). A texture that cannot be read leaves its channel on its
// constant, and says so through message().
//
// A channel the object paints (paint_controller.h) shows the paint's live textures
// instead of its file texture (setPaintTiles).
//
// Materials are display settings, not mesh edits: changing one is not an undo step.

#include "core/image/image_cache.h"
#include "core/material/material.h"
#include "render/pbr_pass.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace cumadh {
class Image;
}

namespace cumadh::app {

class ObjectsDock;
class VulkanViewport;

class MaterialController final : public QObject {
    Q_OBJECT

  public:
    MaterialController(VulkanViewport* viewport, ObjectsDock* objects, QObject* parent);

    // The object the panel edits, if the scene has one.
    std::optional<std::size_t> currentObject() const;
    QString currentObjectName() const;
    // The current object's material (the default without one).
    Material material() const;
    // Replaces the current object's material and shows it.
    void setMaterial(const Material& material);
    // Object `index`'s material (the smoke test sets several).
    void setMaterialOf(std::size_t index, const Material& material);
    // Object `index`'s material (the default for an index past the scene's objects): what
    // a project file saves (ADR-020).
    Material materialOf(std::size_t index) const {
        return index < m_materials.size() ? m_materials[index] : defaultMaterial();
    }

    // The channel's texture: a file, or a UDIM tile set. A file named like a tile of a set
    // ("skin.1001.png" beside "skin.1002.png") becomes the set's "<UDIM>" path. False
    // (with `error`) if nothing can be read there; the material is then unchanged.
    bool setChannelTexture(MaterialChannel channel, const QString& path, QString* error);
    void clearChannelTexture(MaterialChannel channel);
    // Reads every texture of every object's material again.
    void reloadTextures();
    // Whether texture files are still being read for a binding.
    bool loading() const { return m_loading > 0; }
    // Where painted channels' textures come from (paint_controller.h), and showing object
    // `index` again after its paint channels changed.
    using PaintTiles =
        std::function<std::vector<render::MaterialTextureTile>(std::size_t object, MaterialChannel)>;
    void setPaintTiles(PaintTiles tiles) { m_paintTiles = std::move(tiles); }
    void refresh(std::size_t index);
    // Whether the current object paints `channel`: the viewport then shows the paint
    // layers, not the channel's texture file (QA 2026-10: the panel said a loaded texture
    // was shown when the paint covered it).
    bool channelPainted(MaterialChannel channel) const;

    // Material presets (MUDBOX_PARITY §1 "Material Presets"): JSON files. Texture paths are
    // saved as they are; relative paths in a loaded file are relative to it.
    bool saveMaterial(const QString& path, QString* error) const;
    bool loadMaterial(const QString& path, QString* error);

    // `path`, or the "<UDIM>" pattern of the tile set it is a tile of.
    static QString udimPatternFor(const QString& path);

  signals:
    void changed(); // the current object, or its material
    void message(const QString& text);
    // Texture files asked for by a binding have been read (or failed); it is shown.
    void texturesLoaded();
    // An object was shown again after its paint channels changed (refresh()).
    void paintedChannelsChanged();

  private:
    void onSceneChanged();
    void show(std::size_t index);
    // The tile files of `path`: (tile, file) pairs, or empty with `error` if there are none.
    std::vector<std::pair<int, QString>> tileFilesOf(const QString& path, QString& error) const;
    // Reads `files` on a worker thread into m_images, then shows object `index` again.
    void load(std::size_t index, QStringList files);

    VulkanViewport* m_viewport;
    ObjectsDock* m_objects;
    std::vector<Material> m_materials; // per scene object
    // Decoded textures by file (core/image/image_cache.h): those no material shows are
    // evicted, least recently used first, past kImageCacheBytes.
    static constexpr uint64_t kImageCacheBytes = uint64_t{1} << 30;
    ImageCache m_images{kImageCacheBytes};
    QHash<QString, QString> m_failed; // file -> why it could not be read
    std::vector<uint64_t> m_requests; // per object: the latest show() whose files are loading
    int m_loading = 0;
    PaintTiles m_paintTiles;
};

} // namespace cumadh::app
