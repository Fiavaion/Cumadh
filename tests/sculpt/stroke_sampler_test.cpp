// The stroke sampler: steady stroke, smoothing, spacing and pressure mapping
// (ARCHITECTURE §3, MUDBOX_PARITY §3).

#include "sculpt/stroke_sampler.h"

#include "stroke_test_support.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;

namespace {

BrushPreset presetWithRadius(float radius, float spacing) {
    BrushPreset preset;
    preset.size = radius;
    preset.spacing = spacing;
    return preset;
}

// The documented pipeline, written over whole arrays: each stage finishes before the
// next starts, so every point sees the whole stroke. The incremental sampler must match
// it exactly, which shows it never emits a dab before the dab is final. It shares only
// ArcLengthResampler (segment arithmetic) and the dab formula with the sampler.
std::vector<Dab> referenceSample(const std::vector<input::PointerSample>& samples,
                                 const BrushPreset& preset) {
    std::vector<StrokePoint> path;
    for (const input::PointerSample& raw : samples) {
        const input::PointerSample s = input::normalized(raw);
        StrokePoint p;
        p.x = s.position.x;
        p.y = s.position.y;
        p.timeSeconds = s.timeSeconds;
        p.pressure = s.pressure;
        p.tiltX = s.tiltX;
        p.tiltY = s.tiltY;
        if (path.empty() || !preset.steadyStroke) {
            path.push_back(p);
            continue;
        }
        const StrokePoint& brush = path.back();
        const double dx = p.x - brush.x;
        const double dy = p.y - brush.y;
        const double distance = std::hypot(dx, dy);
        if (distance > preset.steadyStrokeDistance) {
            const double keep = preset.steadyStrokeDistance / distance;
            StrokePoint pulled = p;
            pulled.x = p.x - dx * keep;
            pulled.y = p.y - dy * keep;
            path.push_back(pulled);
        }
    }

    const std::size_t half = static_cast<std::size_t>(std::round(preset.smoothing));
    if (half > 0 && !path.empty()) {
        ArcLengthResampler evener;
        std::vector<StrokePoint> even;
        for (const StrokePoint& p : path) {
            evener.add(p);
            StrokePoint out;
            while (evener.next(out)) {
                even.push_back(out);
                evener.advance(1.0);
            }
        }
        if (even.empty()) {
            even.push_back(path.front());
        } else if (std::hypot(path.back().x - even.back().x, path.back().y - even.back().y) > 1e-9) {
            even.push_back(path.back());
        }
        path.clear();
        const std::size_t last = even.size() - 1;
        for (std::size_t i = 0; i <= last; ++i) {
            const std::size_t h = std::min({i, half, last - i});
            double sumX = 0.0;
            double sumY = 0.0;
            for (std::size_t j = i - h; j <= i + h; ++j) {
                sumX += even[j].x;
                sumY += even[j].y;
            }
            StrokePoint p = even[i];
            p.x = sumX / static_cast<double>(2 * h + 1);
            p.y = sumY / static_cast<double>(2 * h + 1);
            p.directionX = 0.0;
            p.directionY = 0.0;
            path.push_back(p);
        }
    }

    const auto makeDab = [&preset](const StrokePoint& p) {
        Dab dab;
        dab.position = {static_cast<float>(p.x), static_cast<float>(p.y)};
        dab.radius =
            preset.size *
            (preset.sizeOnPressure.enabled ? preset.sizeOnPressure.curve.evaluate(p.pressure) : 1.0f);
        dab.strength =
            preset.strength / 100.0f *
            (preset.strengthOnPressure.enabled ? preset.strengthOnPressure.curve.evaluate(p.pressure) : 1.0f);
        dab.pressure = p.pressure;
        dab.tiltX = p.tiltX;
        dab.tiltY = p.tiltY;
        dab.direction = {static_cast<float>(p.directionX), static_cast<float>(p.directionY)};
        dab.timeSeconds = p.timeSeconds;
        return dab;
    };
    std::vector<Dab> dabs;
    ArcLengthResampler spacer;
    for (const StrokePoint& p : path) {
        spacer.add(p);
        StrokePoint out;
        while (spacer.next(out)) {
            dabs.push_back(makeDab(out));
            spacer.advance(std::max(static_cast<double>(preset.spacing * dabs.back().radius), 0.5));
        }
    }
    if (dabs.empty() && !path.empty()) {
        dabs.push_back(makeDab(path.front()));
    }
    return dabs;
}

// A wobbly pen stroke with varying pressure and tilt, and a pause in the middle.
std::vector<input::PointerSample> wobblyPenStroke() {
    std::vector<input::PointerSample> samples;
    Jitter jitter(7);
    for (int i = 0; i < 300; ++i) {
        const float t = static_cast<float>(i) / 299.0f;
        const float x = 100.0f + 600.0f * t + 2.5f * jitter.next();
        const float y = 300.0f + 120.0f * t * t + 2.5f * jitter.next();
        const float pressure = 0.1f + 0.8f * t * (1.0f - t) * 4.0f * 0.9f;
        samples.push_back(penSample(i * 0.005, x, y, pressure, 30.0f * t, -10.0f * t));
        if (i == 150) {
            for (int k = 0; k < 20; ++k) { // the pen rests; the driver keeps reporting
                samples.push_back(penSample(i * 0.005 + k * 0.001, x, y, pressure));
            }
        }
    }
    return samples;
}

double rmsDistanceFromLine(const std::vector<Dab>& dabs, float lineY, float minX, float maxX) {
    double sum = 0.0;
    int count = 0;
    for (const Dab& dab : dabs) {
        if (dab.position.x >= minX && dab.position.x <= maxX) {
            sum += static_cast<double>(dab.position.y - lineY) * (dab.position.y - lineY);
            ++count;
        }
    }
    REQUIRE(count > 0);
    return std::sqrt(sum / count);
}

} // namespace

TEST_CASE("Spacing: a 1000 px drag at radius 50 and 10 % spacing gives a dab every 5 px", "[stroke]") {
    const std::vector<input::PointerSample> drag = straightDrag({100.0f, 200.0f}, {1100.0f, 200.0f}, 3.0f);
    const std::vector<Dab> dabs = sampleStroke(drag, presetWithRadius(50.0f, 0.1f));

    REQUIRE(dabs.size() == 201); // 0, 5, ..., 1000
    for (std::size_t i = 0; i < dabs.size(); ++i) {
        INFO("dab " << i);
        CHECK(dabs[i].position.x == Catch::Approx(100.0f + 5.0f * static_cast<float>(i)).margin(1e-3));
        CHECK(dabs[i].position.y == 200.0f);
        CHECK(dabs[i].radius == 50.0f);
        CHECK(dabs[i].strength == 0.25f); // Sculpt strength 25; a mouse has pressure 1
        CHECK(dabs[i].direction == Vec2{1.0f, 0.0f});
    }
    // Time is interpolated along the path: samples are 1 ms per 3 px.
    CHECK(dabs[3].timeSeconds == Catch::Approx(0.005));
}

TEST_CASE("Spacing follows the previous dab's radius and never drops below 0.5 px", "[stroke]") {
    BrushPreset preset = presetWithRadius(40.0f, 0.25f);
    preset.sizeOnPressure.enabled = true;
    std::vector<input::PointerSample> samples;
    for (int i = 0; i <= 200; ++i) { // pressure 0.2 -> 1 over 400 px
        samples.push_back(penSample(i * 0.001, 2.0f * i, 0.0f, 0.2f + 0.8f * static_cast<float>(i) / 200.0f));
    }
    const std::vector<Dab> dabs = sampleStroke(samples, preset);
    REQUIRE(dabs.size() > 10);
    for (std::size_t i = 1; i < dabs.size(); ++i) {
        INFO("dab " << i);
        CHECK(dabs[i].position.x - dabs[i - 1].position.x ==
              Catch::Approx(0.25f * dabs[i - 1].radius).margin(1e-3));
        CHECK(dabs[i].radius > dabs[i - 1].radius);
    }

    const std::vector<Dab> tiny = sampleStroke(straightDrag({0.0f, 0.0f}, {100.0f, 0.0f}, 1.0f),
                                               presetWithRadius(1.0f, 0.01f)); // 0.01 px asked
    CHECK(tiny.size() == 201);
}

TEST_CASE("A stroke that never moves is one dab at the press point", "[stroke]") {
    std::vector<input::PointerSample> samples(5, penSample(0.0, 30.0f, 40.0f, 0.5f));
    for (const bool steady : {false, true}) {
        for (const float smoothing : {0.0f, 5.0f}) {
            BrushPreset preset;
            preset.steadyStroke = steady;
            preset.smoothing = smoothing;
            const std::vector<Dab> dabs = sampleStroke(samples, preset);
            REQUIRE(dabs.size() == 1);
            CHECK(dabs[0].position == Vec2{30.0f, 40.0f});
            CHECK(dabs[0].direction == Vec2{0.0f, 0.0f});
            CHECK(dabs[0].strength == Catch::Approx(0.125f)); // 25 % x pressure 0.5
        }
    }
    CHECK(sampleStroke({}, BrushPreset{}).empty());
}

TEST_CASE("Steady stroke: jitter within the string distance does not move the brush", "[stroke]") {
    // A pen held still with a shaky hand: 400 samples within 18 px of the press point.
    std::vector<input::PointerSample> shaky;
    Jitter jitter(42);
    for (int i = 0; i < 400; ++i) {
        const float angle = 3.14159265f * jitter.next();
        const float radius = 18.0f * std::fabs(jitter.next());
        shaky.push_back(
            penSample(i * 0.005, 500.0f + radius * std::cos(angle), 500.0f + radius * std::sin(angle), 1.0f));
    }
    shaky.front().position = {500.0f, 500.0f};

    BrushPreset preset = presetWithRadius(20.0f, 0.1f);
    const std::vector<Dab> unsteady = sampleStroke(shaky, preset);
    CHECK(unsteady.size() > 100); // without Steady Stroke every wiggle leaves dabs

    preset.steadyStroke = true;
    preset.steadyStrokeDistance = 20.0f;
    const std::vector<Dab> steady = sampleStroke(shaky, preset);
    REQUIRE(steady.size() == 1);
    CHECK(steady[0].position == Vec2{500.0f, 500.0f});

    // Moving on, the brush follows `distance` behind the pointer along its path.
    std::vector<input::PointerSample> thenDrag = shaky;
    for (int i = 1; i <= 100; ++i) {
        thenDrag.push_back(penSample(2.0 + i * 0.005, 500.0f + 3.0f * i, 500.0f, 1.0f));
    }
    const std::vector<Dab> dragged = sampleStroke(thenDrag, preset);
    REQUIRE(dragged.size() > 100);
    CHECK(dragged.back().position.x <= 800.0f - 20.0f + 1e-3f);
    CHECK(dragged.back().position.x > 800.0f - 20.0f - 2.0f - 1e-3f); // within one spacing
    CHECK(dragged.back().position.y == Catch::Approx(500.0f).margin(1.0));
}

TEST_CASE("Smoothing cuts zig-zag jitter on a straight stroke at least fivefold", "[stroke]") {
    // A line along y = 0 drawn with a +-3 px zig-zag every 4 px of travel.
    std::vector<input::PointerSample> zigzag;
    for (int i = 0; i <= 250; ++i) {
        zigzag.push_back(penSample(i * 0.004, 4.0f * i, i % 2 == 0 ? 3.0f : -3.0f, 1.0f));
    }
    BrushPreset preset = presetWithRadius(20.0f, 0.1f);
    const double raw = rmsDistanceFromLine(sampleStroke(zigzag, preset), 0.0f, 50.0f, 950.0f);

    preset.smoothing = 12.0f;
    const std::vector<Dab> smoothed = sampleStroke(zigzag, preset);
    const double reduced = rmsDistanceFromLine(smoothed, 0.0f, 50.0f, 950.0f);
    INFO("RMS off the line: " << raw << " px raw, " << reduced << " px smoothed");
    CHECK(raw > 1.0);
    CHECK(reduced < raw / 5.0);

    // The window shrinks at the ends, so the stroke keeps its first and last points.
    CHECK(smoothed.front().position == Vec2{0.0f, 3.0f});
    CHECK(smoothed.back().position.x == Catch::Approx(1000.0f).margin(2.0));
}

TEST_CASE("Pressure maps through the size and strength curves only when enabled", "[stroke]") {
    std::string error;
    const std::vector<Vec2> points = {{0.0f, 0.0f}, {0.5f, 0.25f}, {1.0f, 1.0f}};
    const FalloffCurve easeIn = *FalloffCurve::fromPoints(points, error);
    const std::vector<Vec2> floorPoints = {{0.0f, 0.4f}, {1.0f, 1.0f}};
    const FalloffCurve withFloor = *FalloffCurve::fromPoints(floorPoints, error);

    BrushPreset preset = presetWithRadius(40.0f, 0.1f);
    preset.strength = 80.0f;
    const auto click = [&preset](float pressure) {
        const std::vector<input::PointerSample> samples = {penSample(0.0, 10.0f, 10.0f, pressure)};
        return sampleStroke(samples, preset).at(0);
    };

    preset.sizeOnPressure = {true, easeIn};
    preset.strengthOnPressure = {true, withFloor};
    CHECK(click(0.5f).radius == 10.0f); // 40 x 0.25
    CHECK(click(1.0f).radius == 40.0f);
    CHECK(click(0.25f).radius == Catch::Approx(40.0f * easeIn.evaluate(0.25f)));
    CHECK(click(0.0f).strength == Catch::Approx(0.8f * 0.4f));
    CHECK(click(0.5f).strength == Catch::Approx(0.8f * 0.7f));
    CHECK(click(0.5f).pressure == 0.5f);
    CHECK(click(1.7f).pressure == 1.0f); // clamped as input::normalized does

    preset.sizeOnPressure.enabled = false;
    preset.strengthOnPressure.enabled = false;
    CHECK(click(0.5f).radius == 40.0f);
    CHECK(click(0.1f).strength == 0.8f);
}

TEST_CASE("Incremental feeding gives bit-identical dabs to a whole-stroke reference", "[stroke]") {
    const std::vector<input::PointerSample> stroke = wobblyPenStroke();

    BrushPreset plain = presetWithRadius(25.0f, 0.2f);
    BrushPreset steady = plain;
    steady.steadyStroke = true;
    steady.steadyStrokeDistance = 15.0f;
    BrushPreset smooth = plain;
    smooth.smoothing = 9.0f;
    BrushPreset everything = steady;
    everything.smoothing = 20.0f;
    everything.sizeOnPressure.enabled = true;
    everything.sizeOnPressure.curve = findFalloffPreset("soft")->curve;

    for (const BrushPreset& preset : {plain, steady, smooth, everything}) {
        INFO("steady " << preset.steadyStroke << ", smoothing " << preset.smoothing);
        const std::vector<Dab> incremental = sampleIncrementally(stroke, preset);
        REQUIRE(incremental.size() > 50);
        CHECK(incremental == referenceSample(stroke, preset));
        CHECK(incremental == sampleStroke(stroke, preset));
        CHECK(incremental == sampleIncrementally(stroke, preset)); // and again
    }
}

TEST_CASE("Dabs are emitted while the stroke is drawn, lagging by the smoothing window", "[stroke]") {
    const std::vector<input::PointerSample> drag = straightDrag({0.0f, 0.0f}, {500.0f, 0.0f}, 2.0f);
    BrushPreset preset = presetWithRadius(20.0f, 0.1f); // a dab every 2 px
    preset.smoothing = 10.0f;
    StrokeSampler sampler(preset);
    std::vector<Dab> live;
    for (const input::PointerSample& sample : drag) {
        sampler.add(sample, live);
        if (sample.position.x >= 12.0f) {
            // Everything up to 10 px (the window) behind the pen is out already.
            INFO("pen at " << sample.position.x);
            REQUIRE_FALSE(live.empty());
            CHECK(live.back().position.x >= sample.position.x - 10.0f - 3.0f);
        }
    }
    const std::size_t beforeFinish = live.size();
    sampler.finish(live);
    CHECK(live.size() - beforeFinish <= 6);
    CHECK(sampler.finished());

    // After finish, and for samples it cannot place, the sampler adds nothing.
    const std::size_t total = live.size();
    sampler.add(penSample(9.0, 900.0f, 0.0f, 1.0f), live);
    sampler.finish(live);
    CHECK(live.size() == total);

    StrokeSampler fresh(BrushPreset{});
    std::vector<Dab> none;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    fresh.add(penSample(0.0, nan, 0.0f, 1.0f), none);
    fresh.finish(none);
    CHECK(none.empty());
}
