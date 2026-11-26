#pragma once

// When the viewport's render thread may start a frame, and how many frames it keeps in
// flight (ADR-032). Plain C++, no Vulkan or Qt, so the policy is unit tested on its own.
//
// With FIFO presentation the display paces the frames (present and acquire block), so
// the pacer adds no wait of its own. With MAILBOX (or IMMEDIATE) nothing blocks, and a
// thread that drew every time something changed would draw at the input rate: a gaming
// mouse orbiting the camera asks for a frame per event, hundreds a second. So a frame
// starts at most kFramesPerRefresh times per display refresh. Twice, not once: the frames
// are not in phase with the display, and a frame that starts the moment a patch arrives
// is shown at the next refresh, where one held back for a whole refresh period may miss
// it. While a stroke is under way (below) three: at 60 Hz the wait for a two-per-refresh slot
// took about 9 ms of the 16 ms stroke budget, and a third start shortens it at a bounded cost
// (at most three frames a refresh, ~180 fps on 60 Hz, only while the pen moves; ADR-032
// amendment). Nothing is drawn when nothing changed (the render thread's frame requests), so
// an idle viewport costs nothing either way.
//
// While a stroke is under way (a patch or paint job with a pen-sample time arrived in
// the last kStrokeHold) the thread keeps one frame in flight instead of two: it waits
// for the previous frame to finish before it picks up the newest patches and records,
// so a patch is never queued behind a frame that cannot show it. Otherwise two frames
// overlap, the CPU recording one while the GPU draws the other.
//
// Times are steady-clock nanoseconds.

#include <cstdint>

namespace cumadh::app {

class FramePacer {
  public:
    static constexpr double kFramesPerRefresh = 2.0;
    static constexpr double kFramesPerRefreshStroking = 3.0; // while stroking(now)
    static constexpr uint64_t kStrokeHoldNs = 100'000'000;   // 100 ms after the last pen sample
    // A refresh rate outside this range is not believed (an unknown screen reports 0):
    // pacing then assumes kAssumedRefreshHz.
    static constexpr double kMinRefreshHz = 24.0;
    static constexpr double kMaxRefreshHz = 480.0;
    static constexpr double kAssumedRefreshHz = 60.0;
    static constexpr uint32_t kMaxFramesInFlight = 2;

    // True when presentation itself paces the frames (FIFO): no wait is added.
    void setPresentPaces(bool paces) { m_presentPaces = paces; }
    bool presentPaces() const { return m_presentPaces; }

    // The least time between frame starts at `nowNs` for a display of `refreshHz` (0 with
    // FIFO; shorter while stroking).
    uint64_t minimumIntervalNs(double refreshHz, uint64_t nowNs) const;
    // The earliest time the next frame may start, seen at `nowNs` (0 before the first frame).
    uint64_t nextFrameAtNs(double refreshHz, uint64_t nowNs) const;

    void frameStarted(uint64_t nowNs) { m_lastFrameNs = nowNs; }
    // A patch or paint job made from pen samples arrived.
    void strokeInput(uint64_t nowNs) {
        m_lastStrokeNs = nowNs;
        m_hasStroked = true;
    }
    bool stroking(uint64_t nowNs) const;
    // Frames that may be in flight when the next one is recorded: 1 while stroking.
    uint32_t framesInFlight(uint64_t nowNs) const { return stroking(nowNs) ? 1 : kMaxFramesInFlight; }

  private:
    bool m_presentPaces = true;
    uint64_t m_lastFrameNs = 0;
    uint64_t m_lastStrokeNs = 0;
    bool m_hasStroked = false;
};

} // namespace cumadh::app
