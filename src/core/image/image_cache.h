#pragma once

// Decoded texture images by file name, with a byte budget (the material textures read for
// the viewport, app/material_controller.h; M4 review F6: the cache only ever grew).
//
// Least recently used images are evicted while the cache holds more than its budget, but
// only images nobody else holds: an image a material binding still shows (another
// shared_ptr to it exists) stays, whatever the budget, so evicting can never make a shown
// texture be read again in a loop. An evicted image is simply read again the next time a
// material asks for it.

#include "core/image/image.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace cumadh {

class ImageCache {
  public:
    explicit ImageCache(uint64_t budgetBytes) : m_budget(budgetBytes) {}

    // The image of `key`, or null; a hit counts as a use.
    std::shared_ptr<const Image> find(const std::string& key);
    // Adds or replaces `key`'s image (a use), then evicts as above.
    void insert(const std::string& key, std::shared_ptr<const Image> image);
    void clear();

    // Evicts least recently used images held by nothing else until the cache is within its
    // budget (or only held images are left).
    void trim();

    uint64_t bytes() const { return m_bytes; }
    uint64_t budget() const { return m_budget; }
    std::size_t size() const { return m_entries.size(); }
    bool contains(const std::string& key) const { return m_entries.count(key) != 0; }

    // Bytes an image's samples take.
    static uint64_t imageBytes(const Image& image) {
        return uint64_t{image.sampleCount()} * bytesPerSample(image.type());
    }

  private:
    struct Entry {
        std::shared_ptr<const Image> image;
        uint64_t lastUse = 0;
        uint64_t bytes = 0;
    };

    uint64_t m_budget = 0;
    uint64_t m_bytes = 0;
    uint64_t m_clock = 0;
    std::map<std::string, Entry> m_entries;
};

} // namespace cumadh
