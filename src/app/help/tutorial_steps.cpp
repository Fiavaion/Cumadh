#include "app/help/tutorial_steps.h"

namespace cumadh::app::tutorial {

bool stepComplete(Step step, const State& baseline, const State& now) {
    switch (step) {
    case Step::Navigate:
        // §2: all three of tumble, track and dolly, in any order.
        return now.orbits > baseline.orbits && now.pans > baseline.pans && now.zooms > baseline.zooms;
    case Step::Brush:
        // §3 / §8 B and M: the Sculpt brush, with both its Size and Strength changed.
        return now.sculptBrush && now.sculptSize != baseline.sculptSize &&
               now.sculptStrength != baseline.sculptStrength;
    case Step::MirrorStroke: return now.symmetricStrokes > baseline.symmetricStrokes; // §3 Mirror
    case Step::Levels:
        // §7 / §8 Shift+D, then Page Up or Page Down.
        return now.levelCount > baseline.levelCount && now.levelSteps > baseline.levelSteps;
    case Step::SculptLayer:
        // §7: a new layer, a stroke on it, and its opacity (Mudbox's layer strength) changed.
        return now.sculptLayers > baseline.sculptLayers && now.sculptStrokes > baseline.sculptStrokes &&
               now.layerOpacity != 100;
    case Step::Freeze:
        // §7 freeze: more of the model frozen than at the start of the step.
        return now.frozenVertices > baseline.frozenVertices;
    case Step::Paint:
        // §9: a paint stroke on a set-up channel.
        return now.paintLayers > 0 && now.paintStrokes > baseline.paintStrokes;
    case Step::Save: return now.saves > baseline.saves;
    }
    return false;
}

void Progress::restart(const State& now) {
    m_current = 0;
    m_status.assign(kStepCount, Status::Pending);
    m_baseline = now;
}

bool Progress::update(const State& now) {
    if (finished() || !stepComplete(step(m_current), m_baseline, now)) {
        return false;
    }
    advance(Status::Done, now);
    return true;
}

void Progress::skip(const State& now) {
    if (!finished()) {
        advance(Status::Skipped, now);
    }
}

void Progress::back(const State& now) {
    if (m_current > 0) {
        --m_current;
    }
    m_status[m_current] = Status::Pending;
    m_baseline = now;
}

void Progress::advance(Status status, const State& now) {
    m_status[m_current] = status;
    ++m_current;
    m_baseline = now;
}

} // namespace cumadh::app::tutorial
