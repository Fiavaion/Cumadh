#include "render/offscreen_frames.h"

#include "core/scene/camera.h"
#include "gpu/device.h"
#include "gpu/timestamps.h"

#include <chrono>
#include <memory>

namespace cumadh::render {

bool renderOffscreenFrames(gpu::Device& device, const Renderer& renderer, int frames,
                           const std::function<Camera(int)>& cameraFor, const DisplayOptions& options,
                           OffscreenTimes& times, std::string& error) {
    const VkExtent2D extent = renderer.extent();
    if (extent.width == 0 || extent.height == 0) {
        error = "the renderer has no target size";
        return false;
    }
    gpu::ImageDesc desc;
    desc.format = renderer.targetFormat();
    desc.extent = extent;
    desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    const gpu::Image image = device.createImage(desc);
    if (!image) {
        error = "could not allocate the offscreen image";
        return false;
    }
    FrameTarget target;
    target.image = image.handle();
    target.view = image.view();
    target.extent = extent;
    target.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; // as a readback would leave it

    std::string timerError;
    const std::unique_ptr<gpu::TimestampQueries> timer = gpu::TimestampQueries::create(device, 1, timerError);

    using Clock = std::chrono::steady_clock;
    times = OffscreenTimes{};
    for (int frame = 0; frame < frames; ++frame) {
        const Camera camera = cameraFor(frame);
        const auto start = Clock::now();
        const bool ok = device.submitAndWait([&](VkCommandBuffer commands) {
            if (timer) {
                timer->begin(commands, 0);
            }
            renderer.record(commands, target, camera, options, {}); // every object shown
            if (timer) {
                timer->end(commands, 0);
            }
        });
        const auto stop = Clock::now();
        if (!ok) {
            error = "an offscreen frame could not be submitted";
            return false;
        }
        times.cpuMs.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
        if (timer) {
            if (const std::optional<double> gpu = timer->read(0)) {
                times.gpuMs.push_back(*gpu);
            }
        }
    }
    return true;
}

} // namespace cumadh::render
