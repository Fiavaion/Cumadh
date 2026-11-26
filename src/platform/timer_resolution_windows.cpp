#include "platform/timer_resolution.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <timeapi.h>

#include <thread>

namespace cumadh::platform {

void TimerResolutionRequest::hold() {
    if (!m_held) {
        m_held = timeBeginPeriod(1) == TIMERR_NOERROR;
    }
}

void TimerResolutionRequest::release() {
    if (m_held) {
        timeEndPeriod(1);
        m_held = false;
    }
}

namespace {

// One timer per sleeping thread, made on first use and closed when the thread ends.
struct HighResolutionTimer {
    HANDLE handle = nullptr;
    HighResolutionTimer() {
        // Windows 10 1803 and later; older systems get nullptr and the fallback below.
        handle =
            CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    }
    ~HighResolutionTimer() {
        if (handle != nullptr) {
            CloseHandle(handle);
        }
    }
    HighResolutionTimer(const HighResolutionTimer&) = delete;
    HighResolutionTimer& operator=(const HighResolutionTimer&) = delete;
};

} // namespace

void preciseSleepUntil(std::chrono::steady_clock::time_point when) {
    thread_local HighResolutionTimer timer;
    const auto remaining = when - std::chrono::steady_clock::now();
    if (remaining <= std::chrono::steady_clock::duration::zero()) {
        return;
    }
    if (timer.handle == nullptr) {
        std::this_thread::sleep_until(when);
        return;
    }
    // Relative due time, negative, in 100 ns units.
    LARGE_INTEGER due;
    due.QuadPart =
        -static_cast<LONGLONG>(std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100);
    if (due.QuadPart == 0 || !SetWaitableTimer(timer.handle, &due, 0, nullptr, nullptr, FALSE)) {
        std::this_thread::sleep_until(when);
        return;
    }
    WaitForSingleObject(timer.handle, INFINITE);
}

} // namespace cumadh::platform
