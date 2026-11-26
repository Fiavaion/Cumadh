#pragma once

// The frame pacing part of the latency benchmarks' reports (`cumadh --bench-stroke`,
// `cumadh --bench-paint`; ADR-032): the present mode the viewport got, the refresh rate it
// paced by, and where the render thread's time went in the frames that showed pen-made
// patches.

#include "core/json/json.h"

#include <vector>

namespace cumadh::app {

class VulkanViewport;
struct FrameStages;

json::Value framePacingJson(const VulkanViewport& viewport, const std::vector<FrameStages>& stages);

} // namespace cumadh::app
