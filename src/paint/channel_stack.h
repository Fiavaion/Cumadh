#pragma once

// The paint layers of one channel of one object, and their composite (PRD M4 "paint
// layers with blend modes and opacity"; MUDBOX_PARITY §7 "Paint layers: same panel,
// per channel", §9 "Layer stack per channel"; ADR-019).
//
// A ChannelStack holds layers bottom first. Every layer is a TiledTexture of the
// stack's format and side, with a name, opacity [0, 1], visibility, lock and blend
// mode, and an id unique in the stack (restored by undo and by loading, like sculpt
// layer ids, ADR-013).
//
// The composite is what the viewport shows and what "export flattened" writes: per
// texel, the visible layers composited bottom first onto a transparent backdrop with
// compositeLayer (blend_mode.h), decoded and re-encoded in the stack's format. It is
// kept up to date incrementally: every change marks the tiles it can affect dirty (a
// paint write its tiles, a property change every tile of the layer), and
// updateComposite() recomputes exactly those, each from all the layers' tiles at that
// key, so an incremental update gives the same bits as recomposing everything (tested).
// A tile no visible layer holds has no composite tile.
//
// PaintDocument is one object's channels (ARCHITECTURE §2.4 "Objects (each a
// MultiresMesh + materials + paint layers)"); the scene integration is a later slice.
//
// Threads: one writer (the stroke worker during a stroke, ADR-011). updateComposite
// shares tiles out over a WorkerPool; each composite tile is written by one thread from
// its own key alone.

#include "paint/blend_mode.h"
#include "paint/channel.h"
#include "paint/tiled_texture.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace cumadh {
class WorkerPool;
}

namespace cumadh::paint {

struct PaintLayer {
    uint32_t id = 0;
    std::string name;
    float opacity = 1.0f; // [0, 1]
    bool visible = true;
    bool locked = false;
    BlendMode blend = BlendMode::Normal;
    TiledTexture texels;
};

class ChannelStack {
  public:
    // An empty stack; `format` must be validFormat and `side` TiledTexture::validSide
    // (throws std::invalid_argument otherwise).
    ChannelStack(PaintChannel channel, int side, const TextureFormat& format);
    ChannelStack(PaintChannel channel, int side) : ChannelStack(channel, side, defaultFormat(channel)) {}

    PaintChannel channel() const { return m_channel; }
    int side() const { return m_side; }
    const TextureFormat& format() const { return m_format; }

    // ---- Layers ----
    const std::vector<PaintLayer>& layers() const { return m_layers; }
    const PaintLayer* layer(uint32_t id) const;
    PaintLayer* layer(uint32_t id);
    std::optional<std::size_t> indexOf(uint32_t id) const;
    // Adds an empty layer on top and returns its id.
    uint32_t addLayer(std::string name);
    // Inserts `layer` at `index` (bottom 0), keeping its id; for loading and undo. False
    // if the id is taken, the index is past the top, or its texture's format or side
    // differ from the stack's.
    bool insertLayer(PaintLayer layer, std::size_t index);
    // Removes the layer; false if there is none.
    bool removeLayer(uint32_t id);
    // Removes the layer and returns it (for undo), or nothing if there is none.
    std::optional<PaintLayer> takeLayer(uint32_t id);
    // Moves the layer to `index` (bottom 0).
    bool moveLayer(uint32_t id, std::size_t index);
    bool setOpacity(uint32_t id, float opacity); // clamped to [0, 1]
    bool setVisible(uint32_t id, bool visible);
    bool setLocked(uint32_t id, bool locked);
    bool setBlendMode(uint32_t id, BlendMode mode);
    bool rename(uint32_t id, std::string name);
    // Whether a stroke may paint the layer: it exists, is visible and unlocked (a stroke
    // onto a hidden layer would change nothing the user can see, as ADR-013 refuses).
    bool acceptsPaint(uint32_t id) const;

    uint32_t nextLayerId() const { return m_nextId; }
    // For loading: ids handed out from here on (at least one above every layer's id).
    void setNextLayerId(uint32_t id);

    // ---- Composite ----
    void markDirty(TileKey key) { m_dirty.insert(key); }
    // Marks every tile `layer` holds dirty (a property change, a removal).
    void markLayerDirty(const PaintLayer& layer);
    bool hasDirtyTiles() const { return !m_dirty.empty(); }
    // Recomposites the dirty tiles and returns them, ascending (the tiles to upload).
    std::vector<TileKey> updateComposite(WorkerPool* pool = nullptr);
    // Marks every tile of every layer and of the composite dirty and updates.
    void recompositeAll(WorkerPool* pool = nullptr);
    const TiledTexture& composite() const { return m_composite; }

    // For the GPU painter (ADR-023), which composites on the GPU and reads the result back:
    // the dirty tiles, ascending, taken (as updateComposite takes them, without computing);
    // every tile marked as recompositeAll marks them; and a composite tile put as it came
    // back (a copy of `tile`, or none when null: no visible layer holds the key).
    std::vector<TileKey> takeDirty();
    void markAllDirty();
    void putComposite(TileKey key, const Tile* tile) { m_composite.put(key, tile); }
    Tile& obtainComposite(TileKey key) { return m_composite.obtain(key); }

    // The bytes the layers and the composite hold.
    std::size_t byteSize() const;

  private:
    PaintChannel m_channel;
    int m_side;
    TextureFormat m_format;
    std::vector<PaintLayer> m_layers;
    uint32_t m_nextId = 1;
    TiledTexture m_composite;
    std::set<TileKey> m_dirty;
};

// The composite of the visible layers of `stack` at `key` written into `out` (which
// must have the stack's format); false (and `out` untouched) if no visible layer holds
// that tile. The one expression both the incremental and the full update use.
bool compositeTile(const ChannelStack& stack, TileKey key, Tile& out);

// One object's paint: a stack per channel that has one.
class PaintDocument {
  public:
    // The channel's stack, created (empty, at `side` and `format`) if absent. Null if
    // the channel already exists with another side or format, or they are invalid.
    ChannelStack* addChannel(PaintChannel channel, int side, const TextureFormat& format);
    ChannelStack* addChannel(PaintChannel channel, int side) {
        return addChannel(channel, side, defaultFormat(channel));
    }
    ChannelStack* channel(PaintChannel channel);
    const ChannelStack* channel(PaintChannel channel) const;
    bool removeChannel(PaintChannel channel);
    const std::map<PaintChannel, ChannelStack>& channels() const { return m_channels; }
    std::map<PaintChannel, ChannelStack>& channels() { return m_channels; }

  private:
    std::map<PaintChannel, ChannelStack> m_channels;
};

} // namespace cumadh::paint
