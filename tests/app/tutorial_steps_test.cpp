// The first-run tutorial's completion rules (app/help/tutorial_steps.h, ADR-030).

#include "app/help/tutorial_steps.h"

#include <catch2/catch_test_macros.hpp>

using cumadh::app::tutorial::Progress;
using cumadh::app::tutorial::State;
using cumadh::app::tutorial::Status;
using cumadh::app::tutorial::Step;
using cumadh::app::tutorial::stepComplete;

namespace {

State start() {
    State state;
    state.sculptBrush = true;
    state.sculptSize = 15.0f;
    state.sculptStrength = 25.0f;
    state.levelCount = 1;
    return state;
}

} // namespace

TEST_CASE("Tutorial: navigating needs a tumble, a track and a dolly", "[tutorial]") {
    const State base = start();
    State now = base;
    now.orbits = 3;
    now.pans = 1;
    CHECK_FALSE(stepComplete(Step::Navigate, base, now));
    now.zooms = 1;
    CHECK(stepComplete(Step::Navigate, base, now));
}

TEST_CASE("Tutorial: the brush step needs the Sculpt brush with a new size and strength", "[tutorial]") {
    const State base = start();
    State now = base;
    now.sculptSize = 40.0f;
    CHECK_FALSE(stepComplete(Step::Brush, base, now));
    now.sculptStrength = 30.0f;
    CHECK(stepComplete(Step::Brush, base, now));
    now.sculptBrush = false; // another brush, or paint mode
    CHECK_FALSE(stepComplete(Step::Brush, base, now));
}

TEST_CASE("Tutorial: only a mirrored stroke completes the mirror step", "[tutorial]") {
    const State base = start();
    State now = base;
    now.sculptStrokes = 2;
    CHECK_FALSE(stepComplete(Step::MirrorStroke, base, now));
    now.symmetricStrokes = 1;
    CHECK(stepComplete(Step::MirrorStroke, base, now));
}

TEST_CASE("Tutorial: the levels step needs a new level and a step between levels", "[tutorial]") {
    const State base = start();
    State now = base;
    now.levelCount = 2;
    CHECK_FALSE(stepComplete(Step::Levels, base, now));
    now.levelSteps = 1;
    CHECK(stepComplete(Step::Levels, base, now));
    now.levelCount = 1; // stepping alone, with no new level
    CHECK_FALSE(stepComplete(Step::Levels, base, now));
}

TEST_CASE("Tutorial: the layer step needs a new layer, a stroke and a new opacity", "[tutorial]") {
    State base = start();
    base.sculptStrokes = 4;
    State now = base;
    now.sculptLayers = 1;
    now.sculptStrokes = 5;
    CHECK_FALSE(stepComplete(Step::SculptLayer, base, now)); // opacity still 100 %
    now.layerOpacity = 40;
    CHECK(stepComplete(Step::SculptLayer, base, now));
    now.sculptStrokes = base.sculptStrokes; // no stroke on it
    CHECK_FALSE(stepComplete(Step::SculptLayer, base, now));
}

TEST_CASE("Tutorial: freezing more of the model completes the freeze step", "[tutorial]") {
    State base = start();
    base.frozenVertices = 10;
    State now = base;
    CHECK_FALSE(stepComplete(Step::Freeze, base, now));
    now.frozenVertices = 5; // unfrozen some
    CHECK_FALSE(stepComplete(Step::Freeze, base, now));
    now.frozenVertices = 200;
    CHECK(stepComplete(Step::Freeze, base, now));
}

TEST_CASE("Tutorial: the paint step needs a stroke on a set-up channel", "[tutorial]") {
    const State base = start();
    State now = base;
    now.paintStrokes = 1;
    CHECK_FALSE(stepComplete(Step::Paint, base, now)); // no channel: nothing was painted
    now.paintLayers = 1;
    CHECK(stepComplete(Step::Paint, base, now));
}

TEST_CASE("Tutorial: saving completes the save step", "[tutorial]") {
    const State base = start();
    State now = base;
    CHECK_FALSE(stepComplete(Step::Save, base, now));
    now.saves = 1;
    CHECK(stepComplete(Step::Save, base, now));
}

TEST_CASE("Tutorial: progress moves on one step per action and resets its baseline", "[tutorial]") {
    Progress progress;
    State state = start();
    progress.restart(state);
    REQUIRE(progress.current() == 0);
    CHECK_FALSE(progress.update(state));

    // One update that would also satisfy the next step (a mirrored stroke) completes only the
    // current one; the next is judged from the new baseline.
    state.orbits = state.pans = state.zooms = 1;
    state.sculptSize = 30.0f;
    state.sculptStrength = 50.0f;
    CHECK(progress.update(state));
    CHECK(progress.current() == 1);
    CHECK(progress.status(0) == Status::Done);
    CHECK_FALSE(progress.update(state)); // size and strength equal the new baseline
    CHECK(progress.current() == 1);
    state.sculptSize = 31.0f;
    state.sculptStrength = 51.0f;
    CHECK(progress.update(state));
    CHECK(progress.current() == 2);
}

TEST_CASE("Tutorial: skip, back and restart", "[tutorial]") {
    Progress progress;
    const State state = start();
    progress.restart(state);
    progress.back(state); // on the first step: stays
    CHECK(progress.current() == 0);
    progress.skip(state);
    CHECK(progress.current() == 1);
    CHECK(progress.status(0) == Status::Skipped);
    progress.back(state);
    CHECK(progress.current() == 0);
    CHECK(progress.status(0) == Status::Pending);
    for (std::size_t i = 0; i < Progress::count(); ++i) {
        progress.skip(state);
    }
    CHECK(progress.finished());
    progress.skip(state); // no effect when finished
    CHECK(progress.current() == Progress::count());
    CHECK_FALSE(progress.update(state));
    progress.back(state); // back from the end: the last step again
    CHECK(progress.current() == Progress::count() - 1);
    CHECK(progress.status(Progress::count() - 1) == Status::Pending);
    progress.restart(state);
    CHECK(progress.current() == 0);
    for (std::size_t i = 0; i < Progress::count(); ++i) {
        CHECK(progress.status(i) == Status::Pending);
    }
}
