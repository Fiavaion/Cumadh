#include "app/viewport/frame_pacer.h"

namespace cumadh::app {

uint64_t FramePacer::minimumIntervalNs(double refreshHz, uint64_t nowNs) const {
    if (m_presentPaces) {
        return 0;
    }
    const bool believable = refreshHz >= kMinRefreshHz && refreshHz <= kMaxRefreshHz;
    const double hz = believable ? refreshHz : kAssumedRefreshHz;
    const double perRefresh = stroking(nowNs) ? kFramesPerRefreshStroking : kFramesPerRefresh;
    return static_cast<uint64_t>(1e9 / (hz * perRefresh));
}

uint64_t FramePacer::nextFrameAtNs(double refreshHz, uint64_t nowNs) const {
    if (m_lastFrameNs == 0) {
        return 0;
    }
    return m_lastFrameNs + minimumIntervalNs(refreshHz, nowNs);
}

bool FramePacer::stroking(uint64_t nowNs) const {
    // Input stamped after `nowNs` (another thread's clock read) counts as current.
    return m_hasStroked && (nowNs < m_lastStrokeNs || nowNs - m_lastStrokeNs < kStrokeHoldNs);
}

} // namespace cumadh::app
