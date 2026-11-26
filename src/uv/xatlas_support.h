#pragma once

// Small helpers around xatlas's C-style API (third_party/xatlas, ADR-025): an owning
// handle, progress reports mapped onto a part of a job's 0..1 range with cancelling, and
// xatlas's messages routed into the log. Private to src/uv.

#include <xatlas.h>

#include <atomic>
#include <functional>
#include <mutex>

namespace cumadh::uv {

// Sends xatlas's messages (warnings about charts it had to re-grow, and so on) to the log
// at debug level instead of stdout. Idempotent and thread-safe.
void routeXatlasMessages();

class AtlasHandle {
  public:
    AtlasHandle() : m_atlas(xatlas::Create()) { routeXatlasMessages(); }
    ~AtlasHandle() { xatlas::Destroy(m_atlas); }
    AtlasHandle(const AtlasHandle&) = delete;
    AtlasHandle& operator=(const AtlasHandle&) = delete;

    xatlas::Atlas* get() const { return m_atlas; }

  private:
    xatlas::Atlas* m_atlas;
};

// Maps xatlas's per-phase percentages onto [from, from + span] of the caller's progress.
// xatlas reports from its worker threads, unsynchronised; this serialises the calls, so
// the caller's function sees one call at a time (from any thread).
class ProgressRange {
  public:
    explicit ProgressRange(const std::function<bool(double)>& progress) : m_progress(progress) {}

    void set(double from, double span) {
        {
            const std::lock_guard lock(m_mutex);
            m_from = from;
            m_span = span;
        }
        report(0.0);
    }
    bool cancelled() const { return m_cancelled.load(); }
    // Reports `fraction` (0..1) of the current part; false once cancelled.
    bool report(double fraction) {
        const std::lock_guard lock(m_mutex);
        if (m_progress && !m_cancelled.load() && !m_progress(m_from + m_span * fraction)) {
            m_cancelled = true;
        }
        return !m_cancelled.load();
    }

    static bool callback(xatlas::ProgressCategory, int percent, void* user) {
        return static_cast<ProgressRange*>(user)->report(percent / 100.0);
    }

  private:
    const std::function<bool(double)>& m_progress;
    std::mutex m_mutex;
    double m_from = 0.0;
    double m_span = 1.0;
    std::atomic<bool> m_cancelled = false;
};

} // namespace cumadh::uv
