#pragma once

// Camera bookmarks (MUDBOX_PARITY §2): nine slots, stored with `Ctrl+1..9` and
// recalled with `1..9` by default (§8). A bookmark is a whole camera, projection and
// tumble pivot included, so recalling an orthographic bookmark returns to orthographic
// and the next tumble turns about the pivot that was set when it was stored.

#include "core/scene/camera.h"

#include <array>
#include <optional>

namespace cumadh {

class CameraBookmarks {
  public:
    static constexpr int kCount = 9;

    // Slots are numbered 1..kCount, as the keys are. Out-of-range numbers are ignored.
    void store(int slot, const Camera& camera) {
        if (valid(slot)) {
            m_slots[static_cast<std::size_t>(slot - 1)] = camera;
        }
    }
    void clear(int slot) {
        if (valid(slot)) {
            m_slots[static_cast<std::size_t>(slot - 1)].reset();
        }
    }
    // The stored camera, or nothing for an empty or invalid slot.
    std::optional<Camera> recall(int slot) const {
        return valid(slot) ? m_slots[static_cast<std::size_t>(slot - 1)] : std::nullopt;
    }
    bool isStored(int slot) const { return recall(slot).has_value(); }

    static bool valid(int slot) { return slot >= 1 && slot <= kCount; }

  private:
    std::array<std::optional<Camera>, kCount> m_slots;
};

} // namespace cumadh
