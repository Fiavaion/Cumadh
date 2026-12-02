#pragma once

// What the user paints to steer Auto UV (PRD M5 "xatlas integration: auto unwrap,
// protect/attract painting, seam painting"; ADR-025; density, ADR-034): four masks over the
// base mesh's vertices, each a float in [0, 1] per vertex, or empty when nothing is painted.
//
//   protect  keeps chart seams away (UV Master's "Protect")
//   attract  draws chart seams to it (UV Master's "Attract")
//   seams    marks where a seam must run; the unwrap turns each painted stroke into a
//            path of edges and forces the cut along it (src/uv/uv_seams.h)
//   density  gives more texels where painted (UV Master's "Density"): fully painted, the
//            texel density the Auto UV dialog's density strength asks for
//
// They belong to the base mesh's vertex numbering, which only Delete Lower Levels changes
// (its new base has more vertices). A mask whose size is not the base's vertex count is
// therefore ignored rather than cleared, so undoing that command makes it apply again.
// Plain data: src/uv reads it, the uv commands change it (undoably), .cumadh v2 stores it
// (density as an optional key older v2 readers skip).

#include <cstddef>
#include <vector>

namespace cumadh {

struct UvControls {
    std::vector<float> protect{};
    std::vector<float> attract{};
    std::vector<float> seams{};
    std::vector<float> density{};

    bool empty() const { return protect.empty() && attract.empty() && seams.empty() && density.empty(); }

    friend bool operator==(const UvControls&, const UvControls&) = default;
};

// Whether `mask` applies to a base of `vertexCount` vertices: painted, one value each.
inline bool maskApplies(const std::vector<float>& mask, std::size_t vertexCount) {
    return !mask.empty() && mask.size() == vertexCount;
}

} // namespace cumadh
