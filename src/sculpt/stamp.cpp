#include "sculpt/stamp.h"

#include "sculpt/brush_preset.h"
#include "sculpt/json_fields.h"
#include "sculpt/json_number.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cumadh::sculpt {
namespace {

constexpr float kDegreesToRadians = 3.14159265358979323846f / 180.0f;
// Below this length a projected axis counts as vanished.
constexpr float kDegenerate = 1e-6f;

constexpr std::array<StampRotation, 3> kRotations = {StampRotation::Fixed, StampRotation::FollowStroke,
                                                     StampRotation::Random};

// `v` without its component along unit `n`.
Vec3 inPlane(Vec3 v, Vec3 n) { return v - n * dot(v, n); }

// Step 2 of the mapping in stamp.h: the unit reference tangent in the plane of `n`.
Vec3 referenceTangent(const StampDabGeometry& dab, Vec3 n, bool followStroke) {
    if (followStroke) {
        const Vec3 along = inPlane(dab.strokeDirection, n);
        if (length(along) > kDegenerate) {
            return normalize(along);
        }
    }
    const Vec3 right = inPlane(dab.cameraRight, n);
    if (length(right) > kDegenerate) {
        return normalize(right);
    }
    // The plane faces sideways: take the camera's up as the stamp's +v axis instead.
    return normalize(cross(normalize(inPlane(dab.cameraUp, n)), n));
}

float smoothstep01(float x) {
    const float t = std::clamp(x, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

std::string_view stampRotationId(StampRotation rotation) {
    switch (rotation) {
    case StampRotation::Fixed: return "fixed";
    case StampRotation::FollowStroke: return "followStroke";
    case StampRotation::Random: return "random";
    }
    return "fixed";
}

json::Value toJson(const StampOptions& options) {
    return json::Object{
        {"enabled", options.enabled},
        {"image", options.image},
        {"rotation", std::string(stampRotationId(options.rotation))},
        {"angle", shortestDecimal(options.angle)},
        {"scale", shortestDecimal(options.scale)},
        {"randomRotation", shortestDecimal(options.randomRotation)},
        {"randomScale", shortestDecimal(options.randomScale)},
        {"randomStrength", shortestDecimal(options.randomStrength)},
        {"randomFlip", options.randomFlip},
        {"invert", options.invert},
        {"fade", shortestDecimal(options.fade)},
        {"overrideSpacing", options.overrideSpacing},
        {"spacing", shortestDecimal(options.spacing)},
    };
}

bool readStampOptions(const json::Value& object, StampOptions& options, std::string& error) {
    if (!object.isObject()) {
        error = "must be an object";
        return false;
    }
    if (const json::Value* rotation = object.find("rotation"); rotation != nullptr) {
        const auto match = std::find_if(kRotations.begin(), kRotations.end(), [&](StampRotation r) {
            return rotation->isString() && rotation->asString() == stampRotationId(r);
        });
        if (match == kRotations.end()) {
            error = "\"rotation\" must be \"fixed\", \"followStroke\" or \"random\"";
            return false;
        }
        options.rotation = *match;
    }
    return readBool(object, "enabled", options.enabled, error) &&
           readString(object, "image", options.image, error) &&
           readNumber(object, "angle", -StampOptions::kMaxAngle, StampOptions::kMaxAngle, false,
                      options.angle, error) &&
           readNumber(object, "scale", 0.0f, StampOptions::kMaxScale, true, options.scale, error) &&
           readNumber(object, "randomRotation", 0.0f, StampOptions::kMaxRandomRotation, false,
                      options.randomRotation, error) &&
           readNumber(object, "randomScale", 0.0f, StampOptions::kMaxRandomScale, false, options.randomScale,
                      error) &&
           readNumber(object, "randomStrength", 0.0f, 1.0f, false, options.randomStrength, error) &&
           readBool(object, "randomFlip", options.randomFlip, error) &&
           readBool(object, "invert", options.invert, error) &&
           readNumber(object, "fade", 0.0f, 1.0f, false, options.fade, error) &&
           readBool(object, "overrideSpacing", options.overrideSpacing, error) &&
           readNumber(object, "spacing", BrushPreset::kMinSpacing, BrushPreset::kMaxSpacing, false,
                      options.spacing, error);
}

float StampRandom::next() {
    uint64_t z = (m_state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z ^= z >> 31;
    return static_cast<float>(z >> 40) * (1.0f / 16777216.0f); // 24 bits: exact in a float
}

StampDabFrame makeStampDabFrame(const StampOptions& options, const AlphaImage& image,
                                const StampDabGeometry& dab, StampRandom& random) {
    // Always four draws per dab, in this order, whatever the options (stamp.h).
    const float rotationDraw = random.next();
    const float scaleDraw = random.next();
    const float strengthDraw = random.next();
    const float flipDraw = random.next();

    Vec3 n = normalize(dab.normal);
    if (length(n) == 0.0f) {
        n = normalize(cross(dab.cameraRight, dab.cameraUp)); // towards the camera
    }
    const Vec3 t0 = referenceTangent(dab, n, options.rotation == StampRotation::FollowStroke);

    float degrees = options.angle + options.randomRotation * (2.0f * rotationDraw - 1.0f);
    if (options.rotation == StampRotation::Random) {
        degrees = 360.0f * rotationDraw;
    }
    const float radians = degrees * kDegreesToRadians;
    const Vec3 t = t0 * std::cos(radians) + cross(n, t0) * std::sin(radians);
    const Vec3 b = cross(n, t);

    const float scaleFactor = 1.0f + options.randomScale * (2.0f * scaleDraw - 1.0f);
    const float halfSide = dab.radius * options.scale * scaleFactor;
    const bool flip = options.randomFlip && flipDraw < 0.5f;

    StampDabFrame frame;
    frame.image = &image;
    frame.centre = dab.centre;
    frame.axisU = t * ((flip ? -1.0f : 1.0f) / halfSide);
    frame.axisV = b * (1.0f / halfSide);
    frame.strength = 1.0f - options.randomStrength * strengthDraw;
    frame.fade = options.fade;
    frame.invert = options.invert;
    return frame;
}

float stampWeight(const StampDabFrame& frame, Vec3 p) {
    const Vec3 d = p - frame.centre;
    const float lu = dot(d, frame.axisU);
    const float lv = dot(d, frame.axisV);
    float value = frame.image->sampleClamped(Vec2{0.5f + 0.5f * lu, 0.5f - 0.5f * lv});
    if (frame.fade > 0.0f) {
        const float toBorder = 1.0f - std::max(std::fabs(lu), std::fabs(lv)); // 1 centre, 0 border
        value *= smoothstep01(toBorder / frame.fade);
    }
    if (frame.invert) {
        value = 1.0f - value;
    }
    return value * frame.strength;
}

} // namespace cumadh::sculpt
