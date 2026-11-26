#include "io/project/project_layout.h"

#include "paint/paint_persistence.h"

#include <cmath>
#include <limits>

namespace cumadh::io::project {

std::string objectDir(std::size_t object) { return "objects/" + std::to_string(object); }

std::string baseEntry(std::size_t object) { return objectDir(object) + "/base.bin"; }

std::string freezeEntry(std::size_t object, std::size_t level) {
    return objectDir(object) + "/freeze" + std::to_string(level) + ".f32";
}

std::string uvControlEntry(std::size_t object, std::string_view mask) {
    return objectDir(object) + "/uv_" + std::string(mask) + ".f32";
}

std::string detailEntry(std::size_t object, std::size_t level) {
    return objectDir(object) + "/level" + std::to_string(level) + "/detail.f32";
}

std::string layerEntry(std::size_t object, std::size_t level, uint32_t layer) {
    return objectDir(object) + "/level" + std::to_string(level) + "/layer" + std::to_string(layer) + ".f32";
}

std::string materialEntry(std::size_t object) { return objectDir(object) + "/material.json"; }

std::string guidesEntry(std::size_t object) { return objectDir(object) + "/guides.bin"; }

std::string paintChannelEntry(std::size_t object, paint::PaintChannel channel) {
    return objectDir(object) + "/paint/" + std::string(paint::paintChannelId(channel)) + ".json";
}

std::string paintImageEntry(std::size_t object, const paint::ChannelStack& stack, uint32_t layer, int udim) {
    return objectDir(object) + "/" + paint::paintLayerFile(stack, layer, udim);
}

namespace {

json::Value vec3ToJson(Vec3 v) { return json::Array{double{v.x}, double{v.y}, double{v.z}}; }

std::optional<Vec3> vec3Field(const json::Value& object, std::string_view key, std::string& error) {
    const json::Value* value = member(object, key, error);
    if (value == nullptr) {
        return std::nullopt;
    }
    if (!value->isArray() || value->asArray().size() != 3) {
        error = "\"" + std::string(key) + "\" must be three numbers";
        return std::nullopt;
    }
    float xyz[3] = {};
    for (std::size_t i = 0; i < 3; ++i) {
        const json::Value& n = value->asArray()[i];
        if (!n.isNumber() || !std::isfinite(static_cast<float>(n.asNumber()))) {
            error = "\"" + std::string(key) + "\" must be three numbers";
            return std::nullopt;
        }
        xyz[i] = static_cast<float>(n.asNumber());
    }
    return Vec3{xyz[0], xyz[1], xyz[2]};
}

} // namespace

json::Value cameraToJson(const Camera& camera) {
    return json::Object{
        {"focus", vec3ToJson(camera.focus)},
        {"pivot", vec3ToJson(camera.pivot)},
        {"distance", double{camera.distance}},
        {"yaw", double{camera.yaw}},
        {"pitch", double{camera.pitch}},
        {"fieldOfViewY", double{camera.fieldOfViewY}},
        {"nearClip", double{camera.nearClip}},
        {"farClip", double{camera.farClip}},
        {"projection", camera.projection == ProjectionMode::Orthographic ? "orthographic" : "perspective"},
    };
}

std::optional<Camera> cameraFromJson(const json::Value& value, std::string& error) {
    if (!value.isObject()) {
        error = "a camera must be an object";
        return std::nullopt;
    }
    Camera camera;
    const std::optional<Vec3> focus = vec3Field(value, "focus", error);
    const std::optional<Vec3> pivot = focus ? vec3Field(value, "pivot", error) : std::nullopt;
    const std::optional<float> distance = pivot ? floatField(value, "distance", error) : std::nullopt;
    const std::optional<float> yaw = distance ? floatField(value, "yaw", error) : std::nullopt;
    const std::optional<float> pitch = yaw ? floatField(value, "pitch", error) : std::nullopt;
    const std::optional<float> fov = pitch ? floatField(value, "fieldOfViewY", error) : std::nullopt;
    const std::optional<float> nearClip = fov ? floatField(value, "nearClip", error) : std::nullopt;
    const std::optional<float> farClip = nearClip ? floatField(value, "farClip", error) : std::nullopt;
    const std::optional<std::string> projection =
        farClip ? stringField(value, "projection", error) : std::nullopt;
    if (!projection) {
        return std::nullopt;
    }
    if (*projection != "perspective" && *projection != "orthographic") {
        error = "\"projection\" must be \"perspective\" or \"orthographic\"";
        return std::nullopt;
    }
    if (!(*distance > 0.0f) || !(*fov > 0.0f) || !(*nearClip > 0.0f) || !(*farClip > *nearClip)) {
        error = "the camera's distance, field of view or clipping planes are out of range";
        return std::nullopt;
    }
    camera.focus = *focus;
    camera.pivot = *pivot;
    camera.distance = *distance;
    camera.yaw = *yaw;
    camera.pitch = *pitch;
    camera.fieldOfViewY = *fov;
    camera.nearClip = *nearClip;
    camera.farClip = *farClip;
    camera.projection =
        *projection == "orthographic" ? ProjectionMode::Orthographic : ProjectionMode::Perspective;
    return camera;
}

const json::Value* member(const json::Value& object, std::string_view key, std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        error = "\"" + std::string(key) + "\" is missing";
    }
    return value;
}

std::optional<std::string> stringField(const json::Value& object, std::string_view key, std::string& error) {
    const json::Value* value = member(object, key, error);
    if (value == nullptr) {
        return std::nullopt;
    }
    if (!value->isString()) {
        error = "\"" + std::string(key) + "\" must be a string";
        return std::nullopt;
    }
    return value->asString();
}

std::optional<bool> boolField(const json::Value& object, std::string_view key, std::string& error) {
    const json::Value* value = member(object, key, error);
    if (value == nullptr) {
        return std::nullopt;
    }
    if (!value->isBool()) {
        error = "\"" + std::string(key) + "\" must be true or false";
        return std::nullopt;
    }
    return value->asBool();
}

std::optional<uint64_t> countField(const json::Value& object, std::string_view key, uint64_t max,
                                   std::string& error) {
    const json::Value* value = member(object, key, error);
    if (value == nullptr) {
        return std::nullopt;
    }
    if (!value->isNumber() || !(value->asNumber() >= 0.0) || value->asNumber() > static_cast<double>(max) ||
        std::floor(value->asNumber()) != value->asNumber()) {
        error = "\"" + std::string(key) + "\" must be a whole number from 0 to " + std::to_string(max);
        return std::nullopt;
    }
    return static_cast<uint64_t>(value->asNumber());
}

std::optional<float> floatField(const json::Value& object, std::string_view key, std::string& error) {
    const json::Value* value = member(object, key, error);
    if (value == nullptr) {
        return std::nullopt;
    }
    if (!value->isNumber() || !std::isfinite(static_cast<float>(value->asNumber()))) {
        error = "\"" + std::string(key) + "\" must be a number";
        return std::nullopt;
    }
    return static_cast<float>(value->asNumber());
}

} // namespace cumadh::io::project
