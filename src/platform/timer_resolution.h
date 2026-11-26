#pragma once

// Short, precise waits (ADR-032).
//
// Windows wakes a waiting thread on its timer interrupt, every 15.6 ms by default, so a
// condition variable told to wait 4.2 ms waits about 15 ms. A process that asks for 1 ms
// resolution (timeBeginPeriod) gets on-time wake-ups, at some cost in power while it
// holds the request; since Windows 10 2004 another process's request no longer helps.
// macOS and Linux wake threads on time already: both calls below are then plain.
//
// Qt-free and Vulkan-free; implemented per OS in timer_resolution_<os>.cpp.

#include <chrono>

namespace cumadh::platform {

// A held request for 1 ms timer resolution for this process. The viewport's render thread
// holds one while it paces its own frames and a frame is due (ADR-032) and lets it go when
// the viewport has been idle for a while. One object is used by one thread.
class TimerResolutionRequest {
  public:
    TimerResolutionRequest() = default;
    ~TimerResolutionRequest() { release(); }
    TimerResolutionRequest(const TimerResolutionRequest&) = delete;
    TimerResolutionRequest& operator=(const TimerResolutionRequest&) = delete;

    void hold();    // no effect if already held
    void release(); // no effect if not held
    bool held() const { return m_held; }

  private:
    bool m_held = false;
};

// Sleeps until `when` with about a millisecond of accuracy without raising the process's
// timer resolution (Windows: a high-resolution waitable timer), so a caller (the latency
// benchmarks' pen-sample clock) does not change how precisely the rest of the process
// wakes. Not interruptible.
void preciseSleepUntil(std::chrono::steady_clock::time_point when);

} // namespace cumadh::platform
