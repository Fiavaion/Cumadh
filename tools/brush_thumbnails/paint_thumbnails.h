#pragma once

// The paint brushes' thumbnails (MUDBOX_PARITY §9 "Painting"): each brush's own stroke run
// by paint::PaintStroke, as the app's paint stroke job runs it, on a UV-mapped patch, and
// rendered with the sculpt thumbnails' camera and lighting (thumbnail_render.h).

#include "sculpt_thumbnails.h"

#include <string>
#include <vector>

namespace cumadh::thumbnails {

// One thumbnail per paint::PaintBrushKind, in the Paint Tools tray's order, named by
// paint::paintBrushId. False, with `error`, if a stroke could not run.
bool renderPaintThumbnails(std::vector<Thumbnail>& out, std::string& error);

} // namespace cumadh::thumbnails
