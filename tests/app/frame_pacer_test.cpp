// The render thread's frame pacing policy (src/app/viewport/frame_pacer.h, ADR-032): no wait
// of its own under FIFO, at most two frame starts per refresh otherwise, and one frame in
// flight while a stroke is under way; and the present mode it is given (gpu/swapchain.h).

#include "app/viewport/frame_pacer.h"
#include "gpu/swapchain.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

using cre::app::FramePacer;

namespace {
constexpr uint64_t kMs = 1'000'000;
} // namespace

TEST_CASE("Frame pacer: FIFO presentation paces, so no wait is added", "[frame-pacer]") {
    FramePacer pacer;
    pacer.setPresentPaces(true);
    pacer.frameStarted(1'000 * kMs);
    CHECK(pacer.minimumIntervalNs(60.0) == 0);
    CHECK(pacer.nextFrameAtNs(60.0) == 1'000 * kMs);
}

TEST_CASE("Frame pacer: MAILBOX starts at most two frames per refresh", "[frame-pacer]") {
    FramePacer pacer;
    pacer.setPresentPaces(false);
    CHECK(pacer.nextFrameAtNs(120.0) == 0); // the first frame may start at once
    CHECK(pacer.minimumIntervalNs(60.0) == 8'333'333);
    CHECK(pacer.minimumIntervalNs(120.0) == 4'166'666);
    pacer.frameStarted(1'000 * kMs);
    CHECK(pacer.nextFrameAtNs(120.0) == 1'000 * kMs + 4'166'666);
    // A screen that reports no or a silly rate is paced as 60 Hz.
    CHECK(pacer.minimumIntervalNs(0.0) == 8'333'333);
    CHECK(pacer.minimumIntervalNs(10'000.0) == 8'333'333);
    CHECK(pacer.minimumIntervalNs(FramePacer::kMaxRefreshHz) == 1'041'666);
}

TEST_CASE("Frame pacer: one frame in flight while a stroke is under way", "[frame-pacer]") {
    FramePacer pacer;
    const uint64_t t = 5'000 * kMs;
    CHECK_FALSE(pacer.stroking(t)); // no pen input yet
    CHECK(pacer.framesInFlight(t) == 2);
    pacer.strokeInput(t);
    CHECK(pacer.stroking(t));
    CHECK(pacer.framesInFlight(t + 99 * kMs) == 1);
    CHECK(pacer.framesInFlight(t + 100 * kMs) == 2); // the stroke has ended
    // Input stamped by another thread just after this thread read the clock still counts.
    CHECK(pacer.framesInFlight(t - 1 * kMs) == 1);
}

TEST_CASE("Present mode: MAILBOX where offered with three images, else FIFO", "[frame-pacer]") {
    using cre::gpu::choosePresentMode;
    using cre::gpu::PresentPreference;
    const std::vector<VkPresentModeKHR> all{VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR,
                                            VK_PRESENT_MODE_IMMEDIATE_KHR};
    const std::vector<VkPresentModeKHR> fifoOnly{VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};
    CHECK(choosePresentMode(PresentPreference::Auto, all, 0) == VK_PRESENT_MODE_MAILBOX_KHR);
    CHECK(choosePresentMode(PresentPreference::Auto, all, 3) == VK_PRESENT_MODE_MAILBOX_KHR);
    // Too few images for MAILBOX (review F2): FIFO.
    CHECK(choosePresentMode(PresentPreference::Auto, all, 2) == VK_PRESENT_MODE_FIFO_KHR);
    CHECK(choosePresentMode(PresentPreference::Mailbox, all, 1) == VK_PRESENT_MODE_FIFO_KHR);
    CHECK(choosePresentMode(PresentPreference::Auto, fifoOnly, 0) == VK_PRESENT_MODE_FIFO_KHR);
    CHECK(choosePresentMode(PresentPreference::Fifo, all, 0) == VK_PRESENT_MODE_FIFO_KHR);
    CHECK(choosePresentMode(PresentPreference::Immediate, all, 2) == VK_PRESENT_MODE_IMMEDIATE_KHR);
    CHECK(choosePresentMode(PresentPreference::Immediate, {VK_PRESENT_MODE_FIFO_KHR}, 0) ==
          VK_PRESENT_MODE_FIFO_KHR);
}
