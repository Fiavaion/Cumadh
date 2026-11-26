#pragma once

// Walks a polyline that grows one point at a time and places output points along it at
// chosen arc-length distances: the "resample(spacing)" step of the stroke pipeline
// (ARCHITECTURE §3). The StrokeSampler uses one to space its dabs and, when stroke
// smoothing is on, another to even out the raw path at 1 px before averaging it.
//
// Usage, for each new input point:
//
//   resampler.add(point);
//   StrokePoint out;
//   while (resampler.next(out)) {
//       use(out);
//       resampler.advance(spacingAfter(out)); // may differ per output point
//   }
//
// The first output lies on the first input point, but is only produced once the path
// has moved (so it can carry the direction of travel); a path that never moves produces
// nothing here, and the caller decides what a click means (first()). Every output is
// final: later input never changes it. Arithmetic is in double and follows a fixed
// order, so the same input gives bit-identical output.

namespace cumadh::sculpt {

// A point of the stroke path in screen pixels, with the pen state at that point.
struct StrokePoint {
    double x = 0.0;
    double y = 0.0;
    double timeSeconds = 0.0;
    float pressure = 0.0f;
    float tiltX = 0.0f;
    float tiltY = 0.0f;
    // The unit direction of travel where the point was placed, or (0, 0) if unknown.
    double directionX = 0.0;
    double directionY = 0.0;

    friend bool operator==(const StrokePoint&, const StrokePoint&) = default;
};

class ArcLengthResampler {
  public:
    // Output that lands within this distance past a segment's end is placed on the
    // end, so that a 1000 px path with 5 px spacing ends with a point at 1000 px despite
    // rounding.
    static constexpr double kEndTolerancePx = 1e-9;

    void add(const StrokePoint& point);

    // The next output point, if the path so far reaches it.
    bool next(StrokePoint& out);
    // Moves the next output point `spacing` pixels (> 0) further along the path.
    void advance(double spacing);

    bool empty() const { return !m_started; }
    const StrokePoint& first() const { return m_first; } // precondition: !empty()
    const StrokePoint& last() const { return m_end; }    // precondition: !empty()

  private:
    bool m_started = false;
    StrokePoint m_first;
    StrokePoint m_start; // the current segment, m_start -> m_end
    StrokePoint m_end;
    double m_length = 0.0;
    double m_nextAt = 0.0; // distance from m_start to the next output point
};

} // namespace cumadh::sculpt
