#pragma once

// Renders frames into an image that is never presented, so their rate is not tied to
// the display's refresh (vsync). The viewport benchmark (`cumadh --bench-render`) uses it
// for its uncapped numbers: the viewport always presents in FIFO mode.
//
// Each frame is recorded, submitted and waited for before the next one, so the CPU
// time per frame is an upper bound of what a pipelined loop would take; the GPU time
// (timestamps) is the renderer's own cost.

#include "render/renderer.h"

#include <functional>
#include <string>
#include <vector>

namespace cumadh::render {

struct OffscreenTimes {
    std::vector<double> cpuMs; // record + submit + wait, per frame
    std::vector<double> gpuMs; // GPU timestamps around the frame; empty if unsupported
};

// Draws `frames` frames with `renderer` at its current target size (resize() must have
// been called) and format, using cameraFor(i) for frame i, with every mesh shown.
// False with `error` on failure.
bool renderOffscreenFrames(gpu::Device& device, const Renderer& renderer, int frames,
                           const std::function<Camera(int)>& cameraFor, const DisplayOptions& options,
                           OffscreenTimes& times, std::string& error);

} // namespace cumadh::render
