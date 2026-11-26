// Pointer samples and the input recorder ring (PRD M1 tablet input, ARCHITECTURE §3).

#include "core/input/input_recorder.h"
#include "core/input/pointer_sample.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>

using Catch::Matchers::WithinAbs;
using namespace cumadh::input;

namespace {

PointerSample penAt(double time, float pressure) {
    PointerSample sample;
    sample.timeSeconds = time;
    sample.position = {10.0f, 20.0f};
    sample.pressure = pressure;
    sample.kind = PointerKind::Pen;
    sample.device = PointerDevice::Stylus;
    sample.phase = PointerPhase::Move;
    sample.buttons = 1;
    return sample;
}

} // namespace

TEST_CASE("Pressure is clamped into 0..1 and NaN becomes 0", "[pointer]") {
    CHECK(clampPressure(0.25f) == 0.25f);
    CHECK(clampPressure(0.0f) == 0.0f);
    CHECK(clampPressure(1.0f) == 1.0f);
    CHECK(clampPressure(1.0001f) == 1.0f);
    CHECK(clampPressure(1.7f) == 1.0f);
    CHECK(clampPressure(-0.2f) == 0.0f);
    CHECK(clampPressure(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK(clampPressure(std::numeric_limits<float>::infinity()) == 1.0f);
}

TEST_CASE("normalized clamps tilt and wraps rotation", "[pointer]") {
    PointerSample sample = penAt(0.0, 2.0f);
    sample.tiltX = 120.0f;
    sample.tiltY = -95.0f;
    sample.rotation = 270.0f;
    const PointerSample n = normalized(sample);
    CHECK(n.pressure == 1.0f);
    CHECK(n.tiltX == 90.0f);
    CHECK(n.tiltY == -90.0f);
    CHECK_THAT(n.rotation, WithinAbs(-90.0, 1e-4));

    sample.rotation = -180.0f;
    CHECK(normalized(sample).rotation == 180.0f);
    sample.rotation = std::numeric_limits<float>::quiet_NaN();
    sample.tiltX = std::numeric_limits<float>::infinity();
    CHECK(normalized(sample).rotation == 0.0f);
    CHECK(normalized(sample).tiltX == 0.0f);

    // In-range values pass through untouched.
    PointerSample plain = penAt(1.5, 0.4f);
    plain.tiltX = -35.0f;
    plain.tiltY = 12.5f;
    plain.rotation = 45.0f;
    CHECK(normalized(plain) == plain);
}

TEST_CASE("A mouse sample has full pressure and no tilt", "[pointer]") {
    const PointerSample sample = mouseSample(2.0, {5.0f, 6.0f}, PointerPhase::Press, 1);
    CHECK(sample.pressure == 1.0f);
    CHECK(sample.tiltX == 0.0f);
    CHECK(sample.tiltY == 0.0f);
    CHECK(sample.kind == PointerKind::Mouse);
    CHECK(sample.device == PointerDevice::Mouse);
    CHECK(sample.phase == PointerPhase::Press);
    CHECK(sample.position == cumadh::Vec2{5.0f, 6.0f});
}

TEST_CASE("The recorder keeps samples in order and clamps them", "[recorder]") {
    InputRecorder recorder(8);
    CHECK(recorder.empty());
    CHECK(recorder.capacity() == 8);
    recorder.record(penAt(0.000, 0.5f));
    recorder.record(penAt(0.005, 1.5f));
    recorder.record(penAt(0.010, -1.0f));
    REQUIRE(recorder.size() == 3);
    CHECK(recorder.totalRecorded() == 3);
    CHECK(recorder.at(0).pressure == 0.5f);
    CHECK(recorder.at(1).pressure == 1.0f);
    CHECK(recorder.at(2).pressure == 0.0f);
    CHECK(recorder.latest().timeSeconds == 0.010);
}

TEST_CASE("A full recorder overwrites its oldest samples", "[recorder]") {
    InputRecorder recorder(4);
    for (int i = 0; i < 10; ++i) {
        recorder.record(penAt(i, static_cast<float>(i) / 10.0f));
    }
    REQUIRE(recorder.size() == 4);
    CHECK(recorder.totalRecorded() == 10);
    CHECK(recorder.at(0).timeSeconds == 6.0);
    CHECK(recorder.at(3).timeSeconds == 9.0);
    CHECK(recorder.latest().timeSeconds == 9.0);

    recorder.clear();
    CHECK(recorder.empty());
    CHECK(recorder.totalRecorded() == 0);
    recorder.record(penAt(20.0, 0.3f));
    CHECK(recorder.size() == 1);
    CHECK(recorder.at(0).timeSeconds == 20.0);
}

TEST_CASE("Event rate is measured from sample timestamps", "[recorder]") {
    InputRecorder recorder;
    CHECK(recorder.eventRate(1.0) == 0.0);
    recorder.record(penAt(0.0, 0.5f));
    CHECK(recorder.eventRate(1.0) == 0.0); // one sample has no rate

    // 200 Hz for 2 s, then a 1 s window sees exactly 200 intervals.
    recorder.clear();
    for (int i = 0; i <= 400; ++i) {
        recorder.record(penAt(i * 0.005, 0.5f));
    }
    CHECK_THAT(recorder.eventRate(1.0), WithinAbs(200.0, 1e-6));

    // Samples older than the window do not count.
    recorder.record(penAt(10.0, 0.5f));
    CHECK(recorder.eventRate(1.0) == 0.0);
    recorder.record(penAt(10.1, 0.5f));
    CHECK_THAT(recorder.eventRate(1.0), WithinAbs(10.0, 1e-6));
}
