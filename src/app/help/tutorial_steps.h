#pragma once

// The first-run tutorial's steps and when each counts as done (PRD M6 "first-run tutorial
// scene"; the must "A student who knows Mudbox completes the tutorial scene without
// documentation"). Qt-free, so the completion rules are unit-tested on their own
// (tests/app/tutorial_steps_test.cpp); TutorialController fills a State from the app.
//
// Each step is judged from two snapshots of the app: the one taken when the step began
// (the baseline) and the current one. Counters only ever grow, so "the user did X during
// this step" is "X's counter is higher than at the baseline", whatever else happened in
// between. A step that is done moves the tutorial on and the current state becomes the
// next step's baseline, so one action never completes two steps.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cumadh::app::tutorial {

// What the tutorial watches. Counters are cumulative since the tutorial started.
struct State {
    // Navigation (MUDBOX_PARITY §2): camera changes seen, by kind.
    uint64_t orbits = 0; // the view direction changed (tumble)
    uint64_t pans = 0;   // the focus moved at the same distance (track)
    uint64_t zooms = 0;  // the distance changed (dolly, wheel)

    // The brush (§3): whether the Sculpt brush is the current tool (and paint mode is off),
    // and the Sculpt brush's Size and Strength.
    bool sculptBrush = false;
    float sculptSize = 0.0f;
    float sculptStrength = 0.0f;

    // Strokes that finished, by what they did.
    uint64_t sculptStrokes = 0;    // sculpting (any sculpt brush but Freeze)
    uint64_t symmetricStrokes = 0; // the same, with a mirror mode on
    uint64_t paintStrokes = 0;     // in paint mode

    // Subdivision levels (§7) of the current object, and level steps (Page Up / Page Down)
    // seen: the shown level changed while the level count stayed the same.
    std::size_t levelCount = 0;
    uint64_t levelSteps = 0;

    // Sculpt layers (§7) on the shown level, and the current layer's opacity in percent
    // (100 with no layer).
    std::size_t sculptLayers = 0;
    int layerOpacity = 100;

    // Frozen vertices on the shown level (§7 freeze).
    std::size_t frozenVertices = 0;

    // Painting (§9): paint mode, and the layers of the current channel (0 before it is set up).
    bool paintMode = false;
    std::size_t paintLayers = 0;

    // Projects saved (File > Save Project or Save Project As).
    uint64_t saves = 0;
};

// In the order the tutorial teaches them.
enum class Step {
    Navigate,     // tumble, track and dolly the camera
    Brush,        // the Sculpt brush, with a new Size and Strength
    MirrorStroke, // a stroke with a mirror mode on
    Levels,       // add a level and step between levels
    SculptLayer,  // a new sculpt layer, sculpted, its opacity changed
    Freeze,       // freeze part of the model
    Paint,        // paint on a paint layer
    Save,         // save the project
};
inline constexpr std::size_t kStepCount = 8;

enum class Status { Pending, Done, Skipped };

// Whether `step` is complete, judged from its baseline and the current state.
bool stepComplete(Step step, const State& baseline, const State& now);

// Which step the tutorial is on, the status of each, and the baseline of the current one.
class Progress {
  public:
    // Back at the first step, every step pending, with `now` as its baseline.
    void restart(const State& now);

    // The current step's index; count() when every step is done or skipped.
    std::size_t current() const { return m_current; }
    bool finished() const { return m_current >= kStepCount; }
    static constexpr std::size_t count() { return kStepCount; }
    static Step step(std::size_t index) { return static_cast<Step>(index); }
    Status status(std::size_t index) const { return m_status[index]; }
    const State& baseline() const { return m_baseline; }

    // Marks the current step done and moves on if `now` completes it. True if it did.
    bool update(const State& now);
    // Leaves the current step undone and moves on. No effect when finished.
    void skip(const State& now);
    // Returns to the previous step (pending again), or stays on the first.
    void back(const State& now);

  private:
    void advance(Status status, const State& now);

    std::size_t m_current = 0;
    std::vector<Status> m_status = std::vector<Status>(kStepCount, Status::Pending);
    State m_baseline;
};

} // namespace cumadh::app::tutorial
