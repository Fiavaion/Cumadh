#pragma once

// The front half of the stroke pipeline (ARCHITECTURE §3): pointer samples in, dabs
// out, all in screen space. The world-space half (ray cast, gather, operator) comes with
// multires and the BVH.
//
//   PointerSample ─► steady stroke ─► smoothing ─► spacing ─► pressure mapping ─► Dab
//
// 1. Steady stroke (MUDBOX_PARITY §3 "Steady Stroke (on/off, distance)"): a lazy mouse.
//    The brush point starts where the stroke starts and is tied to the pointer by a
//    string `steadyStrokeDistance` pixels long. While the pointer is within that
//    distance the brush does not move, so hand jitter smaller than the string is
//    ignored; beyond it the brush is pulled along the line to the pointer until the
//    string is taut again. At release the brush stays where the string left it.
// 2. Smoothing (PRD M2 "stroke smoothing"; off when `smoothing` is 0): the path from
//    step 1 is resampled every 1 px, and each point is replaced by the average of the
//    points up to `smoothing` px either side of it along the path. The window shrinks
//    symmetrically near the ends, so the stroke still starts and ends where it did.
//    Working in path length, not samples, makes the result the same for a 133 Hz and
//    a 1 kHz pen. A point is emitted once the points after it that its window needs
//    have arrived, so the output lags the pen by `smoothing` px.
// 3. Spacing (§3 "Stamp Spacing"): dabs are placed along the path at
//    spacing x radius pixels apart, where radius is that of the previous dab (it varies
//    with Size on Pressure), and never closer than kMinSpacingPx. The first dab lies on
//    the first point of the path. A stroke that never moves gives exactly one dab, at
//    the press point, when it is finished (a click, as Imprint needs).
// 4. Pressure (§3 "Strength on Pressure, Size on Pressure"): each dab's radius is
//    size x sizeCurve(pressure) if Size on Pressure is on, else size; its strength is
//    strength / 100 x strengthCurve(pressure) if Strength on Pressure is on, else
//    strength / 100.
//
// Pressure, tilt and time are interpolated linearly along the path. The sampler is
// incremental: add() each sample as it arrives and it appends the dabs that are final,
// and finish() appends the rest at stroke end. It is deterministic: the same samples
// give bit-identical dabs, however they are fed in. It takes every sample it is given
// as part of the stroke; choosing which samples belong to a stroke (press to release)
// is the caller's job.

#include "core/input/pointer_sample.h"
#include "core/math/vec.h"
#include "sculpt/arc_length_resampler.h"
#include "sculpt/brush_preset.h"

#include <cstddef>
#include <span>
#include <vector>

namespace cumadh::sculpt {

struct Dab {
    Vec2 position;         // screen pixels, as PointerSample::position
    float radius = 0.0f;   // screen pixels
    float strength = 0.0f; // 0..1
    float pressure = 0.0f; // the pen pressure at the dab, 0..1
    float tiltX = 0.0f;    // degrees, as PointerSample
    float tiltY = 0.0f;
    // The unit direction of travel in screen space (y down), for orienting stamps
    // (MUDBOX_PARITY §5); (0, 0) for the single dab of a stroke that never moved.
    Vec2 direction;
    double timeSeconds = 0.0;

    friend bool operator==(const Dab&, const Dab&) = default;
};

class StrokeSampler {
  public:
    // Dabs never come closer than this, whatever the spacing and radius.
    static constexpr double kMinSpacingPx = 0.5;
    // The step of the even path that smoothing averages over.
    static constexpr double kSmoothingStepPx = 1.0;

    explicit StrokeSampler(const BrushPreset& preset);

    // Feeds the next sample of the stroke (normalised with input::normalized) and
    // appends the dabs that became final to `out`. Ignored after finish().
    void add(const input::PointerSample& sample, std::vector<Dab>& out);
    // Ends the stroke and appends the remaining dabs to `out`. Later calls do nothing.
    void finish(std::vector<Dab>& out);

    bool finished() const { return m_finished; }

  private:
    void steadyStage(const StrokePoint& point, std::vector<Dab>& out);
    void smoothingStage(const StrokePoint& point, std::vector<Dab>& out);
    void emitSmoothed(std::size_t index, std::size_t halfWindow, std::vector<Dab>& out);
    void dabStage(const StrokePoint& point, std::vector<Dab>& out);
    Dab makeDab(const StrokePoint& point) const;

    BrushPreset m_preset;
    bool m_finished = false;

    // Steady stroke: the brush point, once the stroke has started.
    bool m_hasBrush = false;
    StrokePoint m_brush;

    // Smoothing: the path resampled every kSmoothingStepPx, and how many of its points
    // have been averaged and passed on.
    std::size_t m_smoothingHalfWindow = 0; // in points; 0 = smoothing off
    ArcLengthResampler m_evenPath;
    std::vector<StrokePoint> m_even;
    std::size_t m_smoothedCount = 0;

    // Spacing.
    ArcLengthResampler m_dabPath;
    std::size_t m_dabCount = 0;
};

// The whole stroke at once: add() of every sample, then finish().
std::vector<Dab> sampleStroke(std::span<const input::PointerSample> samples, const BrushPreset& preset);

} // namespace cumadh::sculpt
