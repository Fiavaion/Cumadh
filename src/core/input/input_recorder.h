#pragma once

// The InputRecorder of ARCHITECTURE §3: a fixed-size ring of the most recent pointer
// samples. The UI thread records into it and does nothing else with input, so a
// pen at 200-1000 Hz costs one copy per event. Oldest samples are overwritten.
//
// Readers: the Tablet diagnostics panel (M1) and, from M2, the stroke pipeline, which
// moves samples into its StrokeQueue for the worker thread. The recorder itself is not
// thread-safe: use it from the UI thread only.

#include "core/input/pointer_sample.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cumadh::input {

class InputRecorder {
  public:
    // About 4 s of a 1 kHz pen, or 20 s at the more common 200 Hz.
    static constexpr std::size_t kDefaultCapacity = 4096;

    explicit InputRecorder(std::size_t capacity = kDefaultCapacity);

    // Stores normalized(sample) (pressure clamped to 0..1), dropping the oldest sample
    // if the ring is full.
    void record(const PointerSample& sample);
    void clear();

    std::size_t capacity() const { return m_ring.size(); }
    std::size_t size() const { return m_size; }
    bool empty() const { return m_size == 0; }
    // Samples recorded since construction or clear(), including overwritten ones.
    uint64_t totalRecorded() const { return m_total; }

    // Retained samples by age: at(0) is the oldest, at(size() - 1) the latest.
    // Preconditions: index < size(); latest() needs !empty().
    const PointerSample& at(std::size_t index) const;
    const PointerSample& latest() const { return at(m_size - 1); }

    // Samples per second over the `windowSeconds` before the latest sample, from their
    // timestamps: (n - 1) / (time of the latest - time of the first in the window).
    // 0 with fewer than two samples in the window.
    double eventRate(double windowSeconds) const;

  private:
    std::vector<PointerSample> m_ring;
    std::size_t m_next = 0; // where the next sample goes
    std::size_t m_size = 0;
    uint64_t m_total = 0;
};

} // namespace cumadh::input
