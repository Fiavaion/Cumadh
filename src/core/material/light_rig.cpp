#include "core/material/light_rig.h"

#include "core/json/format_name.h"

#include <cmath>
#include <numbers>

namespace cumadh {
namespace {

constexpr std::string_view kFormat = "cumadh-lights";
constexpr const char* kLightIds[kRigLightCount] = {"key", "fill", "rim"};

float radians(float degrees) { return degrees * std::numbers::pi_v<float> / 180.0f; }

json::Value vecToJson(Vec3 v) { return json::Array{double(v.x), double(v.y), double(v.z)}; }

// Reads an optional finite number; false with `error` if present and not one, or outside
// [minimum, maximum].
bool readNumber(const json::Value& object, const char* key, float& out, std::string& error,
                double minimum = -1e30, double maximum = 1e30) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        return true;
    }
    if (!value->isNumber() || !std::isfinite(value->asNumber()) || value->asNumber() < minimum ||
        value->asNumber() > maximum) {
        error = std::string("\"") + key + "\" must be a finite number";
        if (minimum > -1e30) {
            error += " of at least " + std::to_string(static_cast<int>(minimum));
        }
        return false;
    }
    out = static_cast<float>(value->asNumber());
    return true;
}

bool readBool(const json::Value& object, const char* key, bool& out, std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        return true;
    }
    if (!value->isBool()) {
        error = std::string("\"") + key + "\" must be true or false";
        return false;
    }
    out = value->asBool();
    return true;
}

bool readLight(const json::Value& value, const std::string& name, DirectionalLight& light,
               std::string& error) {
    if (!value.isObject()) {
        error = "the \"" + name + "\" light must be an object";
        return false;
    }
    if (!readBool(value, "enabled", light.enabled, error) ||
        !readNumber(value, "azimuth", light.azimuthDegrees, error, -360.0, 360.0) ||
        !readNumber(value, "elevation", light.elevationDegrees, error, -90.0, 90.0) ||
        !readNumber(value, "intensity", light.intensity, error, 0.0)) {
        error = "light \"" + name + "\": " + error;
        return false;
    }
    if (const json::Value* colour = value.find("colour")) {
        if (!colour->isArray() || colour->asArray().size() != 3) {
            error = "light \"" + name + "\": \"colour\" must be three numbers (linear RGB)";
            return false;
        }
        float rgb[3] = {};
        for (std::size_t i = 0; i < 3; ++i) {
            const json::Value& c = colour->asArray()[i];
            if (!c.isNumber() || !std::isfinite(c.asNumber()) || c.asNumber() < 0.0) {
                error = "light \"" + name + "\": \"colour\" must hold finite numbers of 0 or more";
                return false;
            }
            rgb[i] = static_cast<float>(c.asNumber());
        }
        light.colour = {rgb[0], rgb[1], rgb[2]};
    }
    return true;
}

} // namespace

const char* rigLightId(RigLight light) { return kLightIds[static_cast<std::size_t>(light)]; }

LightRig defaultLightRig() {
    LightRig rig;
    rig.light(RigLight::Key) = {true, -40.0f, 35.0f, {1.0f, 0.95f, 0.88f}, 1.2f};
    rig.light(RigLight::Fill) = {true, 55.0f, 10.0f, {0.85f, 0.92f, 1.0f}, 0.3f};
    rig.light(RigLight::Rim) = {true, 160.0f, 40.0f, {1.0f, 1.0f, 1.0f}, 0.9f};
    return rig;
}

Vec3 lightDirection(const DirectionalLight& light) {
    const float azimuth = radians(light.azimuthDegrees);
    const float elevation = radians(light.elevationDegrees);
    return {std::sin(azimuth) * std::cos(elevation), std::sin(elevation),
            std::cos(azimuth) * std::cos(elevation)};
}

json::Value lightRigToJson(const LightRig& rig) {
    json::Object lights;
    for (std::size_t i = 0; i < kRigLightCount; ++i) {
        const DirectionalLight& light = rig.lights[i];
        lights.emplace_back(kLightIds[i], json::Object{
                                              {"enabled", light.enabled},
                                              {"azimuth", double(light.azimuthDegrees)},
                                              {"elevation", double(light.elevationDegrees)},
                                              {"colour", vecToJson(light.colour)},
                                              {"intensity", double(light.intensity)},
                                          });
    }
    return json::Object{
        {"format", std::string(kFormat)},
        {"version", kLightRigFormatVersion},
        {"followCamera", rig.followCamera},
        {"lights", std::move(lights)},
        {"environment", json::Object{{"file", rig.environment},
                                     {"rotation", double(rig.environmentRotationDegrees)},
                                     {"intensity", double(rig.environmentIntensity)}}},
        {"exposure", double(rig.exposure)},
        {"toneMapping", rig.toneMapping},
    };
}

std::optional<LightRig> lightRigFromJson(const json::Value& document, std::string& error) {
    const json::Value* format = document.find("format");
    if (format == nullptr || !format->isString() || !json::isFormatName(format->asString(), kFormat)) {
        error = "not a light rig file (\"format\" must be \"cumadh-lights\")";
        return std::nullopt;
    }
    const json::Value* version = document.find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() < 1 ||
        version->asNumber() > kLightRigFormatVersion ||
        std::floor(version->asNumber()) != version->asNumber()) {
        error = "unsupported light rig file version (this Cumadh reads version 1)";
        return std::nullopt;
    }
    LightRig rig = defaultLightRig();
    if (!readBool(document, "followCamera", rig.followCamera, error) ||
        !readNumber(document, "exposure", rig.exposure, error, -20.0, 20.0) ||
        !readBool(document, "toneMapping", rig.toneMapping, error)) {
        return std::nullopt;
    }
    if (const json::Value* lights = document.find("lights")) {
        if (!lights->isObject()) {
            error = "\"lights\" must be an object";
            return std::nullopt;
        }
        for (const json::Member& member : lights->asObject()) {
            std::size_t index = kRigLightCount;
            for (std::size_t i = 0; i < kRigLightCount; ++i) {
                index = member.first == kLightIds[i] ? i : index;
            }
            if (index == kRigLightCount) {
                error = "unknown light \"" + member.first + "\" (key, fill or rim)";
                return std::nullopt;
            }
            if (!readLight(member.second, member.first, rig.lights[index], error)) {
                return std::nullopt;
            }
        }
    }
    if (const json::Value* environment = document.find("environment")) {
        if (!environment->isObject()) {
            error = "\"environment\" must be an object";
            return std::nullopt;
        }
        if (const json::Value* file = environment->find("file")) {
            if (!file->isString()) {
                error = "the environment's \"file\" must be a path (or \"\" for the default)";
                return std::nullopt;
            }
            rig.environment = file->asString();
        }
        if (!readNumber(*environment, "rotation", rig.environmentRotationDegrees, error, -360.0, 360.0) ||
            !readNumber(*environment, "intensity", rig.environmentIntensity, error, 0.0)) {
            error = "environment: " + error;
            return std::nullopt;
        }
    }
    return rig;
}

} // namespace cumadh
