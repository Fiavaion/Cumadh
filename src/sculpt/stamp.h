#pragma once

// Stamps (MUDBOX_PARITY §5 "Stamps (alpha applied per dab)"): a greyscale alpha image
// laid on the surface under each dab, so that a vertex's weight becomes
//
//     w = falloff(d / r) x stamp(uv) x pressure x (1 - freeze)      (ARCHITECTURE §3)
//
// This file gives stamp(uv): the options a brush stores (StampOptions), the per-dab
// placement (StampDabFrame, built once per dab by makeStampDabFrame) and the per-vertex
// lookup (stampWeight). The stroke engine calls them in a later slice.
//
// Mapping a vertex into the stamp (the "tangent space" of §5):
//   1. The dab has a centre c on the surface, a radius r and the area-weighted average
//      normal n of the faces under it (WorldDab::averageNormal).
//   2. A reference tangent t0 in the plane of n is chosen:
//        - rotation Fixed or Random, or FollowStroke on a dab that did not move: the
//          camera's right axis projected onto the plane (so at angle 0 the stamp reads
//          upright on screen, whatever the surface's tilt); if that projection
//          vanishes (the plane faces sideways), t0 = up' x n with up' the camera's up
//          axis projected onto the plane;
//        - FollowStroke: the stroke's direction of travel projected onto the plane
//          (§5 "sampled in tangent space aligned to stroke direction"): the image's
//          +u (rightward) axis points the way the stroke goes.
//   3. t0 is turned by the dab's angle about n, counter-clockwise as seen from the side
//      n points to, giving t; the second axis is b = n x t (at angle 0 on a surface
//      facing the camera, t is screen right and b screen up).
//   4. The stamp is a square of half side h = r x scale x (random scale factor) centred
//      on c: a vertex p maps to lu = (p - c).t / h and lv = (p - c).b / h, which drops
//      its height along n (a projection onto the dab's tangent plane), and to
//      uv = (0.5 + lu / 2, 0.5 - lv / 2), so the image's top row lies towards +b. A
//      random flip mirrors lu.
//   5. stamp = image.sampleClamped(uv) (alpha_image.h: 0 outside the square), faded
//      towards the square's border by `fade`, inverted if `invert`, then multiplied by
//      the dab's random strength factor. The result is in [0, 1].
//
// Randomness (§5 "Randomize rotation/scale/strength"): a StampRandom (splitmix64, the
// same sequence on every platform) is seeded once per stroke by the caller, and every
// dab draws exactly four numbers from it whatever the options, so turning one option
// on does not change the jitter of the others and a replayed stroke is identical.

#include "core/json/json.h"
#include "core/math/vec.h"
#include "sculpt/alpha_image.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace cumadh::sculpt {

// §5 "Rotate (fixed / follow stroke / random)".
enum class StampRotation : uint8_t { Fixed, FollowStroke, Random };

// "fixed", "followStroke", "random": the ids stored in brush preset files.
std::string_view stampRotationId(StampRotation rotation);

struct StampOptions {
    // §3 "Use Stamp".
    bool enabled = false;
    // The stamp's name in the stamp library (alpha_library.h), e.g. "Round Soft";
    // empty for none.
    std::string image;
    // §5 Rotate. Fixed: `angle` degrees from the reference tangent. FollowStroke: `angle`
    // degrees from the stroke direction. Random: a uniform angle in [0, 360) per dab.
    StampRotation rotation = StampRotation::Fixed;
    float angle = 0.0f;
    // §5 Scale: the stamp's side as a multiple of the dab's diameter.
    float scale = 1.0f;
    // §5 Randomize rotation: Fixed and FollowStroke add a uniform jitter in
    // [-randomRotation, +randomRotation] degrees per dab.
    float randomRotation = 0.0f;
    // §5 Randomize scale: the stamp's size is multiplied by a uniform factor in
    // [1 - randomScale, 1 + randomScale] per dab.
    float randomScale = 0.0f;
    // §5 Randomize strength: the stamp's weight is multiplied by a uniform factor in
    // [1 - randomStrength, 1] per dab.
    float randomStrength = 0.0f;
    // Mirrors the image left-right on a random half of the dabs (not named in §5; a
    // common stamp option that keeps repeated alphas from looking tiled).
    bool randomFlip = false;
    // §5 Invert: 1 - the image.
    bool invert = false;
    // §5 Fade, read as an edge fade: the image is faded smoothly to black over this
    // fraction of the square's half side next to its border (0: no fade; 1: from the
    // centre out), so an alpha whose border is not black leaves no square edge.
    float fade = 0.0f;
    // §5 Spacing: when set, the stamp's own dab spacing (as BrushPreset::spacing, a
    // fraction of the radius) replaces the brush's while the stamp is in use.
    bool overrideSpacing = false;
    float spacing = 0.1f;

    static constexpr float kMaxAngle = 360.0f;
    static constexpr float kMaxScale = 10.0f;
    static constexpr float kMaxRandomRotation = 180.0f;
    static constexpr float kMaxRandomScale = 0.9f; // keeps the jittered size above 0

    friend bool operator==(const StampOptions&, const StampOptions&) = default;
};

// The members of `options` as a JSON object ("enabled", "image", "rotation", ...).
json::Value toJson(const StampOptions& options);
// Reads the members present in `object` into `options` (absent ones keep their value).
// Fails with `error` on a member of the wrong type or out of range.
bool readStampOptions(const json::Value& object, StampOptions& options, std::string& error);

// splitmix64 (as the Spray scatter in stroke_engine.cpp): the same sequence of floats
// in [0, 1) on every platform, unlike the std:: distributions.
class StampRandom {
  public:
    explicit StampRandom(uint64_t seed) : m_state(seed) {}
    float next();

  private:
    uint64_t m_state;
};

// What the stroke engine knows about a dab, in world space (see WorldDab).
struct StampDabGeometry {
    Vec3 centre;
    float radius = 0.0f;  // world units, > 0
    Vec3 normal;          // the dab's average normal, unit (zero: faces the camera)
    Vec3 strokeDirection; // unit, in the plane of `normal`; zero for a dab that did not move
    Vec3 cameraRight;     // unit
    Vec3 cameraUp;        // unit
};

// One dab's stamp placement: everything stampWeight needs, precomputed.
struct StampDabFrame {
    const AlphaImage* image = nullptr; // not owned; must outlive the frame
    Vec3 centre;
    Vec3 axisU;            // t / h (negated when flipped): lu = (p - centre).axisU
    Vec3 axisV;            // b / h: lv = (p - centre).axisV
    float strength = 1.0f; // the random strength factor, [0, 1]
    float fade = 0.0f;
    bool invert = false;
};

// Places the stamp for one dab, drawing its four random numbers from `random`.
StampDabFrame makeStampDabFrame(const StampOptions& options, const AlphaImage& image,
                                const StampDabGeometry& dab, StampRandom& random);

// The stamp's weight at world position `p`, in [0, 1] (step 5 above). No allocation.
float stampWeight(const StampDabFrame& frame, Vec3 p);

} // namespace cumadh::sculpt
