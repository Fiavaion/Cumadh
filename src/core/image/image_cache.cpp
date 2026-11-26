#include "core/image/image_cache.h"

#include <utility>
#include <vector>

namespace cumadh {

std::shared_ptr<const Image> ImageCache::find(const std::string& key) {
    const auto it = m_entries.find(key);
    if (it == m_entries.end()) {
        return nullptr;
    }
    it->second.lastUse = ++m_clock;
    return it->second.image;
}

void ImageCache::insert(const std::string& key, std::shared_ptr<const Image> image) {
    if (!image) {
        return;
    }
    Entry& entry = m_entries[key];
    m_bytes -= entry.bytes;
    entry.bytes = imageBytes(*image);
    entry.image = std::move(image);
    entry.lastUse = ++m_clock;
    m_bytes += entry.bytes;
    trim();
}

void ImageCache::clear() {
    m_entries.clear();
    m_bytes = 0;
}

void ImageCache::trim() {
    while (m_bytes > m_budget) {
        auto oldest = m_entries.end();
        for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
            const bool heldElsewhere = it->second.image.use_count() > 1;
            if (!heldElsewhere &&
                (oldest == m_entries.end() || it->second.lastUse < oldest->second.lastUse)) {
                oldest = it;
            }
        }
        if (oldest == m_entries.end()) {
            return; // only images something still shows are left
        }
        m_bytes -= oldest->second.bytes;
        m_entries.erase(oldest);
    }
}

} // namespace cumadh
