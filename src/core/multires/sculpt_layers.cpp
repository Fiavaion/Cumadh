#include "core/multires/sculpt_layers.h"

#include "core/math/parallel_for.h"

#include <algorithm>
#include <cmath>

namespace cumadh {

SparseOffsets::SparseOffsets(std::size_t vertexCount)
    : m_count(vertexCount), m_slotOfBlock((vertexCount + kBlockSize - 1) / kBlockSize, kNoBlock) {}

Vec3& SparseOffsets::write(uint32_t v) {
    uint32_t& slot = m_slotOfBlock[v >> kBlockShift];
    if (slot == kNoBlock) {
        slot = static_cast<uint32_t>(m_blocks.size());
        m_blocks.emplace_back(kBlockSize, Vec3{});
    }
    return m_blocks[slot][v & (kBlockSize - 1)];
}

std::vector<uint32_t> SparseOffsets::nonZeroVertices() const {
    // Two passes over chunks of blocks, the chunks on several threads for a large layer
    // (a whole-level layer's toggle lists 5 M vertices, M3 review F3): count each chunk's
    // non-zero vertices, then write them from the chunk's prefix sum. Ascending, the same
    // list one pass would give.
    constexpr std::size_t kBlocksPerChunk = 2048; // 131 072 vertices
    constexpr std::size_t kParallelChunks = 8;
    const std::size_t blocks = m_slotOfBlock.size();
    const std::size_t chunks = (blocks + kBlocksPerChunk - 1) / kBlocksPerChunk;
    const auto eachNonZero = [this, blocks](std::size_t chunk, auto&& found) {
        const std::size_t end = std::min(blocks, (chunk + 1) * kBlocksPerChunk);
        for (std::size_t block = chunk * kBlocksPerChunk; block < end; ++block) {
            const uint32_t slot = m_slotOfBlock[block];
            if (slot == kNoBlock) {
                continue;
            }
            const std::vector<Vec3>& values = m_blocks[slot];
            const auto first = static_cast<uint32_t>(block << kBlockShift);
            const auto last = static_cast<uint32_t>(std::min<std::size_t>(first + kBlockSize, m_count));
            for (uint32_t v = first; v < last; ++v) {
                if (isNonZero(values[v - first])) {
                    found(v);
                }
            }
        }
    };
    std::vector<std::size_t> start(chunks + 1, 0);
    parallelFor(chunks, kParallelChunks, [&](std::size_t begin, std::size_t end) {
        for (std::size_t chunk = begin; chunk < end; ++chunk) {
            std::size_t count = 0;
            eachNonZero(chunk, [&count](uint32_t) { ++count; });
            start[chunk + 1] = count;
        }
    });
    for (std::size_t chunk = 0; chunk < chunks; ++chunk) {
        start[chunk + 1] += start[chunk];
    }
    std::vector<uint32_t> vertices(start[chunks]);
    parallelFor(chunks, kParallelChunks, [&](std::size_t begin, std::size_t end) {
        for (std::size_t chunk = begin; chunk < end; ++chunk) {
            std::size_t next = start[chunk];
            eachNonZero(chunk, [&](uint32_t v) { vertices[next++] = v; });
        }
    });
    return vertices;
}

std::size_t SparseOffsets::byteSize() const {
    std::size_t bytes =
        m_slotOfBlock.capacity() * sizeof(uint32_t) + m_blocks.capacity() * sizeof(std::vector<Vec3>);
    for (const std::vector<Vec3>& block : m_blocks) {
        bytes += block.capacity() * sizeof(Vec3);
    }
    return bytes;
}

std::optional<std::size_t> LayerStack::indexOf(uint32_t id) const {
    for (std::size_t i = 0; i < layers.size(); ++i) {
        if (layers[i].id == id) {
            return i;
        }
    }
    return std::nullopt;
}

const SculptLayer* LayerStack::find(uint32_t id) const {
    const std::optional<std::size_t> i = indexOf(id);
    return i ? &layers[*i] : nullptr;
}

SculptLayer* LayerStack::find(uint32_t id) {
    const std::optional<std::size_t> i = indexOf(id);
    return i ? &layers[*i] : nullptr;
}

std::size_t LayerStack::byteSize() const {
    std::size_t bytes = layers.capacity() * sizeof(SculptLayer);
    for (const SculptLayer& layer : layers) {
        bytes += layer.offsets.byteSize() + layer.name.capacity();
    }
    return bytes;
}

LayerRefusal layerWriteRefusal(const LayerStack& stack, uint32_t id) {
    if (id == kBaseDetail) {
        return LayerRefusal::None;
    }
    const SculptLayer* layer = stack.find(id);
    if (layer == nullptr) {
        return LayerRefusal::Missing;
    }
    if (layer->locked) {
        return LayerRefusal::Locked;
    }
    if (!layer->visible) {
        return LayerRefusal::Hidden;
    }
    if (!(std::fabs(layer->opacity) >= kMinWritableOpacity)) {
        return LayerRefusal::Transparent;
    }
    return LayerRefusal::None;
}

} // namespace cumadh
