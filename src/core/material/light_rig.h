#pragma once

// The viewport's lights (MUDBOX_PARITY §10 "Lighting: 3-point default, IBL from EXR,
// light presets panel"; PRD M4 "lights (3 point + IBL); image-based lighting from EXR";
// ARCHITECTURE ADR-018).
//
// Three directional lights, key, fill and rim, plus an environment image that lights the
// surface from every direction (image-based lighting). Each light comes from a direction
// given as azimuth and elevation in degrees:
//   - with followCamera (the default) the directions are in the camera's frame, so the
//     model stays lit the same way while it is tumbled: azimuth 0 is the direction the
//     camera looks from, positive azimuth is to the camera's right, elevation 90 is
//     straight above the view;
//   - otherwise they are in the world: azimuth 0 is +Z, 90 is +X, elevation 90 is +Y.
// The environment turns about the world's vertical axis by `environmentRotationDegrees`
// and is scaled by `environmentIntensity`; an empty `environment` is the default studio
// image Cumadh ships (assets/environments, tools/gen_environment.py).
// Exposure (in stops, EV) scales everything before tone mapping, which compresses
// highlights into the display's range (§10 "Tone Mapping") or, off, clamps them.
//
// Files: JSON, versioned (lightRigToJson / lightRigFromJson), the light presets'
// format:
//   { "format": "cumadh-lights", "version": 1, "followCamera": true,
//     "lights": { "key": { "enabled": true, "azimuth": -40, "elevation": 35,
//                          "colour": [1, 0.96, 0.9], "intensity": 2.4 }, ... },
//     "environment": { "file": "", "rotation": 0, "intensity": 1 },
//     "exposure": 0, "toneMapping": true }

#include "core/json/json.h"
#include "core/math/vec.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>

namespace cumadh {

enum class RigLight : std::size_t { Key, Fill, Rim };
inline constexpr std::size_t kRigLightCount = 3;

// "key", "fill", "rim".
const char* rigLightId(RigLight light);

struct DirectionalLight {
    bool enabled = true;
    float azimuthDegrees = 0.0f;
    float elevationDegrees = 0.0f;
    Vec3 colour{1.0f, 1.0f, 1.0f}; // linear RGB
    float intensity = 1.0f;        // radiance scale: a white light of 1 on a white diffuse
                                   // surface facing it shows 1 (before exposure)

    friend bool operator==(const DirectionalLight&, const DirectionalLight&) = default;
};

struct LightRig {
    std::array<DirectionalLight, kRigLightCount> lights{};
    bool followCamera = true;
    std::string environment; // an image file (EXR, HDR TIFF...); empty: the default studio
    float environmentRotationDegrees = 0.0f;
    float environmentIntensity = 1.0f;
    float exposure = 0.0f; // stops
    bool toneMapping = true;

    DirectionalLight& light(RigLight l) { return lights[static_cast<std::size_t>(l)]; }
    const DirectionalLight& light(RigLight l) const { return lights[static_cast<std::size_t>(l)]; }

    friend bool operator==(const LightRig&, const LightRig&) = default;
};

// The default studio set-up: a warm key from the upper left in front, a dim cool fill from
// the right, a rim from behind and above; the default environment at intensity 1.
LightRig defaultLightRig();

// The unit vector towards the light (in the camera's frame or the world's, see above).
Vec3 lightDirection(const DirectionalLight& light);

inline constexpr int kLightRigFormatVersion = 1;

json::Value lightRigToJson(const LightRig& rig);
// Nothing (with `error`) if the document is not a Cumadh light rig of a version this Cumadh
// reads, or a value is invalid. Missing members keep their defaults.
std::optional<LightRig> lightRigFromJson(const json::Value& document, std::string& error);

} // namespace cumadh
