#pragma once

// The image half of Cumadh's golden-image tests (PRD §7 "Golden-image: brush strokes, ...
// reference outputs in tests/golden/"), shared by `cumadh --golden-brushes`
// (golden_brushes.h) and the lit-shading golden of `cumadh --smoke-pbr` (smoke_pbr.h).
//
// A frame's central 4:3 region is averaged down to a small fixed size, so a comparison
// does not depend on the screen's scale factor or the window's exact size, and compared
// with a reference PNG by two numbers: the mean absolute difference over all channels
// (0-255 levels) and the share of pixels with some channel off by more than a tolerance
// (edges of silhouettes move by a pixel between GPUs and drivers).

#include <QImage>
#include <QString>

#include <optional>

namespace cumadh::app {

struct ReadbackImage;

struct GoldenDifference {
    double mean = 0.0;     // mean absolute difference over every channel
    double outliers = 0.0; // share of pixels with a channel off by more than the pixel tolerance
    double changed = 0.0;  // share of pixels that differ by more than `changedLevels`
};

// The central 4:3 part of `frame`, averaged down to width x height; nothing (with `error`)
// if the frame is narrower than 4:3 or smaller than that.
std::optional<QImage> reduceFrame(const ReadbackImage& frame, int width, int height, QString& error);

GoldenDifference compareImages(const QImage& a, const QImage& b, int pixelTolerance, int changedLevels);

// The whole frame as an RGB image (for --smoke-output).
QImage frameImage(const ReadbackImage& frame);

} // namespace cumadh::app
