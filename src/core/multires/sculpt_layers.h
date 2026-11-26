#pragma once

// Sculpt layers of one subdivision level (PRD D7 and M3; MUDBOX_PARITY §7 "Sculpt
// layers"; ARCHITECTURE §2.2 `SculptLayer`; ADR-013).
//
// A level above the base keeps, per vertex, its smoothed position, its tangent frame and
// its *base detail* (ADR-008's implicit base layer: what sculpting with no layer selected
// writes). A layer adds one more offset per vertex, in the same tangent frame, with a
// name, an opacity, a visibility (mute) and a lock. The level's final position is
//
//   final = smoothed + frame.toWorld(total)
//   total = detail, then + opacity * offset for every visible layer, bottom layer first,
//           skipping a layer wherever its offset is exactly zero (layeredOffset).
//
// The order is fixed (the stack's order), so the same stored state always gives the same
// bits. Skipping zero offsets makes the result independent of how a layer is stored (an
// unwritten vertex and a vertex written back to zero give the same total), which undo
// relies on, and makes a layer's influence exactly the vertices where it has an offset:
// toggling or re-weighting it recomputes only those (MultiresUndoAccess::refreshFinals).
//
// Opacity runs from -1 to 1 (MUDBOX_PARITY §7 "opacity -100..100 (negative inverts)").
// Offsets are what the brushes asked for at the opacity they were written at (see
// MultiresMesh::setPositions), so a stroke lands where the brush aims whatever the
// opacity; a layer that is hidden, locked or nearly transparent refuses writes
// (layerWriteRefusal).
//
// Storage (ADR-013): SparseOffsets, blocks of 64 consecutive vertices allocated on first
// write. A layer at level 5 of a 5 M-face mesh that nobody has touched costs a 4-byte
// entry per block (0.3 MB); a layer covering the whole level about 13 bytes per vertex
// against a dense array's 12. Ten layers each touching a fifth of that level: about
// 130 MB, where dense arrays would take 600 MB.
//
// Layers exist above the base only: level 0 has no smoothed position or frame to
// express an offset in (a later slice may give it world-space layers).

#include "core/math/vec.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cumadh {

// The layer id that names a level's base detail rather than a layer (every layer's id
// is at least 1).
inline constexpr uint32_t kBaseDetail = 0;

// Opacity below which a layer refuses brush writes: offsets are stored at full weight,
// so writing through an opacity of 0.001 would store a thousand times the stroke.
inline constexpr float kMinWritableOpacity = 0.01f;

inline bool isNonZero(Vec3 v) { return v.x != 0.0f || v.y != 0.0f || v.z != 0.0f; }

// One offset per vertex of a level, stored in blocks of kBlockSize consecutive vertices,
// each allocated (zeroed) on its first write. A block is its own allocation, so a layer
// that grows block by block never holds more than its blocks (no vector doubling).
class SparseOffsets {
  public:
    static constexpr uint32_t kBlockShift = 6;
    static constexpr uint32_t kBlockSize = 1u << kBlockShift;
    static constexpr uint32_t kNoBlock = 0xffffffffu;

    SparseOffsets() = default;
    explicit SparseOffsets(std::size_t vertexCount);

    std::size_t vertexCount() const { return m_count; }

    // The offset of vertex v (< vertexCount()), zero where nothing was written.
    Vec3 at(uint32_t v) const {
        const uint32_t slot = m_slotOfBlock[v >> kBlockShift];
        return slot == kNoBlock ? Vec3{} : m_blocks[slot][v & (kBlockSize - 1)];
    }
    // The offset of vertex v for writing; allocates its block.
    Vec3& write(uint32_t v);

    // Every vertex with a non-zero offset, ascending.
    std::vector<uint32_t> nonZeroVertices() const;
    std::size_t allocatedBlocks() const { return m_blocks.size(); }
    // Bytes held (capacities).
    std::size_t byteSize() const;

  private:
    std::size_t m_count = 0;
    std::vector<uint32_t> m_slotOfBlock;     // per block: its slot in m_blocks, or kNoBlock
    std::vector<std::vector<Vec3>> m_blocks; // kBlockSize values each, in allocation order
};

struct SculptLayer {
    uint32_t id = kBaseDetail; // unique in its level's stack, >= 1
    std::string name;
    float opacity = 1.0f; // -1 to 1
    bool visible = true;  // false: muted
    bool locked = false;  // true: refuses brush writes
    SparseOffsets offsets;
};

// A level's layers, bottom first (the order they are summed in; a panel shows the top
// first).
struct LayerStack {
    std::vector<SculptLayer> layers;
    uint32_t nextId = 1; // the id the next new layer gets

    std::optional<std::size_t> indexOf(uint32_t id) const;
    const SculptLayer* find(uint32_t id) const;
    SculptLayer* find(uint32_t id);
    std::size_t byteSize() const;
};

// The level's total offset at vertex v (see above): `detail`, then each visible layer's
// opacity times its offset, bottom first, where that offset is not zero.
inline Vec3 layeredOffset(Vec3 detail, const LayerStack& stack, uint32_t v) {
    Vec3 total = detail;
    for (const SculptLayer& layer : stack.layers) {
        if (!layer.visible) {
            continue;
        }
        const Vec3 offset = layer.offsets.at(v);
        if (isNonZero(offset)) {
            total = total + offset * layer.opacity;
        }
    }
    return total;
}

// The sum of the visible layers alone at v, and whether any contributed.
inline bool layersOnly(const LayerStack& stack, uint32_t v, Vec3& sum) {
    bool any = false;
    sum = Vec3{};
    for (const SculptLayer& layer : stack.layers) {
        if (!layer.visible) {
            continue;
        }
        const Vec3 offset = layer.offsets.at(v);
        if (isNonZero(offset)) {
            sum = any ? sum + offset * layer.opacity : offset * layer.opacity;
            any = true;
        }
    }
    return any;
}

// Why a brush may not write `id` of a level (kBaseDetail always may, above the base).
enum class LayerRefusal { None, Missing, Locked, Hidden, Transparent };
LayerRefusal layerWriteRefusal(const LayerStack& stack, uint32_t id);

} // namespace cumadh
