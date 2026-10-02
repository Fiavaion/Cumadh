#pragma once

// The objects' materials (MUDBOX_PARITY §9 channels, §10 "Lit (PBR)"; PRD M4 "Materials:
// Mudbox-style material panel"; ADR-018).
//
// Every scene object has a Material (core/material/material.h), the default one until it is
// changed; a new scene starts them all on it. The material panel edits the current object's
// (the Objects panel's current row). Each change becomes a render::MaterialBinding for the
// viewport: the material with the images of its channels' textures, read with io/image
// (a "<UDIM>" path reads every tile of the set, io/image/udim.h; a plain file is tile
// 1001). Images are kept by path, so a second material, or the same one changed, does not
// read a file again; reloadTextures() reads them all again (after they were edited
// elsewhere). A texture that cannot be read leaves its channel on its constant, and says
// so through message().
//
// Materials are display settings, not mesh edits: changing one is not an undo step.

#include "core/material/material.h"
#include "render/pbr_pass.h"

#include <QHash>
#include <QObject>
#include <QString>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace cre {
class Image;
}

namespace cre::app {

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

    // Material presets (MUDBOX_PARITY §1 "Material Presets"): JSON files. Texture paths are
    // saved as they are; relative paths in a loaded file are relative to it.
    bool saveMaterial(const QString& path, QString* error) const;
    bool loadMaterial(const QString& path, QString* error);

    // `path`, or the "<UDIM>" pattern of the tile set it is a tile of.
    static QString udimPatternFor(const QString& path);

  signals:
    void changed(); // the current object, or its material
    void message(const QString& text);

  private:
    void onSceneChanged();
    void show(std::size_t index);
    // The tiles of `path` (read now or kept from before); empty with `error` if none reads.
    std::vector<render::MaterialTextureTile> tilesOf(const QString& path, QString& error);

    VulkanViewport* m_viewport;
    ObjectsDock* m_objects;
    std::vector<Material> m_materials; // per scene object
    QHash<QString, std::shared_ptr<const Image>> m_images;
};

} // namespace cre::app
