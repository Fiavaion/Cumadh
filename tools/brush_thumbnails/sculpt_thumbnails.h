#pragma once

// The sculpt brushes' thumbnails (MUDBOX_PARITY §3 "Sculpt tools"): each brush's own stroke
// run by the app's StrokeWorker on a subdivided patch, then rendered (thumbnail_render.h).

#include "core/image/image.h"

#include <filesystem>
#include <string>
#include <vector>

namespace cumadh::thumbnails {

struct Thumbnail {
    std::string id; // the brush's id: the file is <id>.png
    Image image;
};

// One thumbnail per sculpt::BrushKind, in the brush picker's order, named by
// sculpt::brushId. `assets`: the repository's assets folder (the stamps the stamp-driven
// brushes press). False, with `error`, if a stroke could not run.
bool renderSculptThumbnails(const std::filesystem::path& assets, std::vector<Thumbnail>& out,
                            std::string& error);

} // namespace cumadh::thumbnails
