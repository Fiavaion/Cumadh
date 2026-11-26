#include "app/bench_pacing.h"

#include "app/viewport/vulkan_viewport.h"
#include "core/math/stats.h"

#include <cmath>

namespace cumadh::app {
namespace {

double rounded(double value) { return std::round(value * 1000.0) / 1000.0; }

json::Value summaryJson(const std::vector<double>& ms) {
    const Summary s = summarize(ms);
    return json::Object{{"p50", rounded(s.p50)}, {"p95", rounded(s.p95)}, {"max", rounded(s.max)}};
}

} // namespace

json::Value framePacingJson(const VulkanViewport& viewport, const std::vector<FrameStages>& stages) {
    std::vector<double> interval;
    std::vector<double> fenceWait;
    std::vector<double> acquire;
    std::vector<double> present;
    double singleInFlight = 0.0;
    for (const FrameStages& frame : stages) {
        if (frame.intervalMs > 0.0) {
            interval.push_back(frame.intervalMs);
        }
        fenceWait.push_back(frame.fenceWaitMs);
        acquire.push_back(frame.acquireMs);
        present.push_back(frame.presentMs);
        singleInFlight += frame.framesInFlight == 1 ? 1.0 : 0.0;
    }
    return json::Object{{"presentMode", viewport.presentMode()},
                        {"paceHz", std::round(viewport.pacingRefreshHz() * 10.0) / 10.0},
                        {"framesShowingPatches", static_cast<double>(stages.size())},
                        {"ofThemWithOneFrameInFlight", singleInFlight},
                        {"frameIntervalMs", summaryJson(interval)},
                        {"fenceWaitMs", summaryJson(fenceWait)},
                        {"acquireMs", summaryJson(acquire)},
                        {"presentMs", summaryJson(present)}};
}

} // namespace cumadh::app
