#include "platform/timer_resolution.h"

#include <thread>

namespace cumadh::platform {

// macOS and Linux wake sleeping threads on time: nothing to request.
void TimerResolutionRequest::hold() { m_held = true; }

void TimerResolutionRequest::release() { m_held = false; }

void preciseSleepUntil(std::chrono::steady_clock::time_point when) { std::this_thread::sleep_until(when); }

} // namespace cumadh::platform
