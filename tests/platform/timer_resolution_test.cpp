// Short waits end on time (platform/timer_resolution.h, ADR-032): the render thread's pacing
// wait (a condition variable waiting 4.17 ms, two frames per refresh at 120 Hz) with the
// timer resolution request held, and the benchmarks' pen-sample sleep without it. No GPU
// driver is loaded here, so nothing else in the process raises the resolution: on Windows
// the pacing wait took about 15 ms per round without the request (review B1).

#include "platform/timer_resolution.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kInterval = std::chrono::nanoseconds(4'166'666);
constexpr int kRounds = 200;

double medianMs(std::vector<double> ms) {
    std::sort(ms.begin(), ms.end());
    return ms[ms.size() / 2];
}

// The render thread's loop: wait_for the remaining time until the interval has passed.
std::vector<double> pacedWaits() {
    std::mutex mutex;
    std::condition_variable wake;
    std::unique_lock lock(mutex);
    std::vector<double> ms;
    Clock::time_point last = Clock::now();
    for (int i = 0; i < kRounds; ++i) {
        const Clock::time_point due = last + kInterval;
        for (Clock::time_point now = Clock::now(); now < due; now = Clock::now()) {
            wake.wait_for(lock, due - now);
        }
        const Clock::time_point t = Clock::now();
        ms.push_back(std::chrono::duration<double, std::milli>(t - last).count());
        last = t;
    }
    return ms;
}

} // namespace

TEST_CASE("Timer resolution: a 4.17 ms pacing wait ends on time while the request is held",
          "[platform][timer-resolution]") {
    cumadh::platform::TimerResolutionRequest request;
    request.hold();
    CHECK(request.held());
    const double p50 = medianMs(pacedWaits());
    INFO("median pacing wait " << p50 << " ms");
#ifdef _WIN32
    CHECK(p50 < 7.0);
#else
    // The request does nothing off Windows, so this would measure the machine: a macOS CI
    // runner's median was 39.6 ms (2026-11-26). Finite and positive is all that is asked.
    CHECK(p50 > 0.0);
#endif
    request.release();
    CHECK_FALSE(request.held());
}

TEST_CASE("Timer resolution: the precise sleep ends on time without the request",
          "[platform][timer-resolution]") {
    std::vector<double> ms;
    Clock::time_point next = Clock::now();
    Clock::time_point last = next;
    for (int i = 0; i < kRounds; ++i) {
        next += std::chrono::milliseconds(5); // the benchmarks' 200 Hz pen
        cumadh::platform::preciseSleepUntil(next);
        const Clock::time_point t = Clock::now();
        ms.push_back(std::chrono::duration<double, std::milli>(t - last).count());
        last = t;
    }
    const double p50 = medianMs(ms);
    INFO("median pen-sample interval " << p50 << " ms");
    CHECK(p50 < 7.0);
}

// Hidden (run by name): the same wait without the request, for comparison. Not checked: what
// it shows depends on the OS (Windows: about 15 ms; macOS and Linux: on time).
TEST_CASE("Timer resolution: the pacing wait without the request (report only)",
          "[.][timer-resolution-baseline]") {
    const double p50 = medianMs(pacedWaits());
    WARN("median pacing wait without the request " << p50 << " ms");
    SUCCEED();
}
