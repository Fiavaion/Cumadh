#pragma once

// A recorded stroke as data (PRD §7 golden tests; PRD §5 latency measured "with real
// stroke paths"): which mesh and level, the camera and viewport it was drawn in, the
// brush, its pointer samples and, for a golden reference, the positions the stroke left.
//
// Readers: the brushes' golden tests (cumadh_headless compares positions; `cumadh
// --golden-brushes` renders the result and compares images) and `cumadh --bench-stroke`,
// which replays the paths through the stroke worker. Written only by
// tools/regen_golden.py (brushes), whose diffs must be reviewed.
//
//   {
//     "format": "cumadh-stroke-fixture", "version": 1,
//     "mesh": "tests/data/quad_sphere.obj",    relative to the repository root
//     "level": 3,                              subdivision level the stroke is drawn on
//     "after": "brush_sculpt.json",            optional: a fixture in the same directory
//                                              whose stroke is replayed first
//     "camera": { "focus": [0, 0, 0], "distance": 3.5, "yaw": 0, "pitch": 0,
//                 "fieldOfViewY": 0.6981317, "nearClip": 0.01, "farClip": 100,
//                 "orthographic": false },
//     "viewport": [800, 600],                  pixels
//     "brush": "sculpt", "invert": false,
//     "symmetry": "x",                         optional: world X/Y/Z mirror ("x", "y",
//                                              "z"); absent means off (symmetry.h)
//     "stencil": { "options": { ... stencil.h StencilOptions ... },
//                  "placement": { "centre": [400, 300], "angle": 30, "scale": 0.6 } },
//                                              optional: the viewport's stencil
//                                              (MUDBOX_PARITY §5); absent means none
//     "preset": { ... brush_preset.h ... },
//     "samples": [[time, x, y, pressure], ...],
//     "moved": [[vertex, x, y, z], ...]        the level's positions the stroke changed
//   }
//
// Numbers in "samples" and "moved" are shortest round-trip text of the float (time: of
// the double), one row per line, so a regenerated file's diff is readable.
//
// Alpha images (the preset's stamp, the stencil) are named, not stored: the core decodes
// no image files, so whoever replays a fixture resolves the names (resolveFixtureAlphas)
// from its own copy of the default libraries (assets/stamps, assets/stencils).

#include "core/input/pointer_sample.h"
#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "sculpt/alpha_image.h"
#include "sculpt/alpha_library.h"
#include "sculpt/stroke_engine.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cumadh {
class MultiresMesh;
}

namespace cumadh::sculpt {

struct MovedVertex {
    uint32_t vertex = 0;
    Vec3 position;
};

struct StrokeFixture {
    std::string meshPath; // relative to the repository root
    uint32_t level = 0;
    std::string after; // a fixture replayed first (same directory), or empty
    Camera camera;
    Vec2 viewport{800.0f, 600.0f};
    StrokeSettings settings;
    std::vector<input::PointerSample> samples; // time, position and pressure are stored
    std::vector<MovedVertex> moved;            // ascending vertex
};

std::optional<BrushKind> brushKindFromId(std::string_view id);

std::optional<StrokeFixture> parseStrokeFixture(std::string_view text, std::string& error);
std::string writeStrokeFixture(const StrokeFixture& fixture);

// The image called `name` in the stamp or stencil library, or null if there is none.
using AlphaResolver =
    std::function<std::shared_ptr<const AlphaImage>(AlphaKind kind, const std::string& name)>;

// Gives the fixture's settings their images: settings.stampImage when the preset uses a
// stamp, settings.stencil.image when the fixture has a stencil. False, with `error`, if
// one cannot be resolved (a stroke replayed without it would not be the recorded one).
bool resolveFixtureAlphas(StrokeFixture& fixture, const AlphaResolver& resolve, std::string& error);

// Replays the fixture's stroke on `mesh`'s active level (the caller shows fixture.level
// first) through a StrokeEngine, one sample at a time as the worker feeds them. The undo
// record, or null if the stroke moved nothing (or could not start).
std::unique_ptr<StrokeDelta> replayStroke(MultiresMesh& mesh, const StrokeFixture& fixture);

// The vertices whose positions differ (in any bit) between `before` and `after`.
std::vector<MovedVertex> movedVertices(std::span<const Vec3> before, std::span<const Vec3> after);

} // namespace cumadh::sculpt
