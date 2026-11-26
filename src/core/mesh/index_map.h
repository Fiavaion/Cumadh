#pragma once

// A map from mesh indices (vertex or face numbers) to small dense numbers, for work on
// a region of a large mesh: the region's elements get local numbers 0, 1, 2, ... in the
// order they are first inserted, without an array the size of the whole mesh.
//
// Open addressing with linear probing over a power-of-two table kept at most half
// full; keys are uint32 and 0xffffffff is reserved to mark empty cells.

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace cumadh {

class IndexMap {
  public:
    static constexpr uint32_t kMissing = 0xffffffffu;

    explicit IndexMap(uint32_t expected = 16) { rehash(capacityFor(expected)); }

    uint32_t size() const { return m_size; }

    // The local number of `key`, or kMissing.
    uint32_t find(uint32_t key) const {
        for (uint32_t cell = start(key);; cell = (cell + 1) & m_mask) {
            if (m_keys[cell] == key) {
                return m_values[cell];
            }
            if (m_keys[cell] == kMissing) {
                return kMissing;
            }
        }
    }

    // The local number of `key`, given the next free one if it is new. `inserted`
    // tells which.
    uint32_t insert(uint32_t key, bool& inserted) {
        if (2 * (m_size + 1) > m_keys.size()) {
            rehash(static_cast<uint32_t>(m_keys.size() * 2));
        }
        for (uint32_t cell = start(key);; cell = (cell + 1) & m_mask) {
            if (m_keys[cell] == key) {
                inserted = false;
                return m_values[cell];
            }
            if (m_keys[cell] == kMissing) {
                m_keys[cell] = key;
                m_values[cell] = m_size;
                inserted = true;
                return m_size++;
            }
        }
    }

  private:
    static uint32_t capacityFor(uint32_t expected) {
        uint32_t capacity = 16;
        while (capacity < 2 * expected) {
            capacity *= 2;
        }
        return capacity;
    }

    // Fibonacci hashing: the top bits of key * 2^32 / golden ratio.
    uint32_t start(uint32_t key) const {
        return static_cast<uint32_t>((key * 2654435769u) >> m_shift) & m_mask;
    }

    void rehash(uint32_t capacity) {
        std::vector<uint32_t> keys(capacity, kMissing);
        std::vector<uint32_t> values(capacity, 0);
        m_mask = capacity - 1;
        m_shift = 32;
        for (uint32_t c = capacity; c > 1; c >>= 1) {
            --m_shift;
        }
        for (std::size_t i = 0; i < m_keys.size(); ++i) {
            if (m_keys[i] != kMissing) {
                uint32_t cell = start(m_keys[i]);
                while (keys[cell] != kMissing) {
                    cell = (cell + 1) & m_mask;
                }
                keys[cell] = m_keys[i];
                values[cell] = m_values[i];
            }
        }
        m_keys = std::move(keys);
        m_values = std::move(values);
    }

    std::vector<uint32_t> m_keys;
    std::vector<uint32_t> m_values;
    uint32_t m_mask = 0;
    uint32_t m_shift = 28;
    uint32_t m_size = 0;
};

} // namespace cumadh
