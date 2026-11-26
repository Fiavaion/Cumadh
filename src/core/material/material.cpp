#include "core/material/material.h"

#include "core/json/format_name.h"

#include <algorithm>
#include <cmath>

namespace cumadh {
namespace {

constexpr std::string_view kFormat = "cumadh-material";
constexpr const char* kChannelIds[kMaterialChannelCount] = {"diffuse", "specular",   "gloss",   "bump",
                                                            "normal",  "reflection", "emissive"};

float maxComponent(Vec3 v) { return std::max({v.x, v.y, v.z}); }

Vec3 grey(float value) { return {value, value, value}; }

// The perceived brightness glTF's converter uses to find metallic.
float perceivedBrightness(Vec3 c) {
    return std::sqrt(0.299f * c.x * c.x + 0.587f * c.y * c.y + 0.114f * c.z * c.z);
}

// Solves 0.04 m^2 + (d + s - 0.08) m + (0.04 - s) = 0 for the metallic m in [0, 1], where
// d is the diffuse albedo over (1 - 0.04) and s the specular, both as brightness: what
// diffuse = base (1 - 0.04)(1 - m) and specular = 0.04 (1 - m) + base m give together.
float solveMetallic(float diffuseAlbedo, float specular) {
    if (specular < kDielectricF0) {
        return 0.0f;
    }
    const float a = kDielectricF0;
    const float b = diffuseAlbedo / (1.0f - kDielectricF0) + specular - 2.0f * kDielectricF0;
    const float c = kDielectricF0 - specular;
    const float discriminant = std::max(0.0f, b * b - 4.0f * a * c);
    return std::clamp((-b + std::sqrt(discriminant)) / (2.0f * a), 0.0f, 1.0f);
}

json::Value vecToJson(Vec3 v) { return json::Array{double(v.x), double(v.y), double(v.z)}; }

bool finiteNonNegative(double value) { return std::isfinite(value) && value >= 0.0; }

// Reads one channel's object over `slot`; false with `error` if a member is invalid.
bool readChannel(const json::Value& value, MaterialChannel channel, MaterialChannelSlot& slot,
                 std::string& error) {
    const std::string name = materialChannelId(channel);
    if (!value.isObject()) {
        error = "the \"" + name + "\" channel must be an object";
        return false;
    }
    if (const json::Value* enabled = value.find("enabled")) {
        if (!enabled->isBool()) {
            error = "\"enabled\" of \"" + name + "\" must be true or false";
            return false;
        }
        slot.enabled = enabled->asBool();
    }
    if (const json::Value* v = value.find("value")) {
        const bool colour = isColourChannel(channel);
        if (colour) {
            if (!v->isArray() || v->asArray().size() != 3) {
                error = "\"value\" of \"" + name + "\" must be three numbers (linear RGB)";
                return false;
            }
            float rgb[3] = {};
            for (int i = 0; i < 3; ++i) {
                const json::Value& component = v->asArray()[static_cast<std::size_t>(i)];
                if (!component.isNumber() || !finiteNonNegative(component.asNumber())) {
                    error = "\"value\" of \"" + name + "\" must hold finite numbers of 0 or more";
                    return false;
                }
                rgb[i] = static_cast<float>(component.asNumber());
            }
            slot.value = {rgb[0], rgb[1], rgb[2]};
        } else {
            if (!v->isNumber() || !finiteNonNegative(v->asNumber())) {
                error = "\"value\" of \"" + name + "\" must be a finite number of 0 or more";
                return false;
            }
            const bool unitRange =
                channel == MaterialChannel::Gloss || channel == MaterialChannel::Reflection;
            if (unitRange && v->asNumber() > 1.0) {
                error = "\"value\" of \"" + name + "\" must be between 0 and 1";
                return false;
            }
            slot.value = grey(static_cast<float>(v->asNumber()));
        }
    }
    if (const json::Value* texture = value.find("texture")) {
        if (!texture->isString()) {
            error = "\"texture\" of \"" + name + "\" must be a file path (or \"\" for none)";
            return false;
        }
        slot.texture = texture->asString();
    }
    if (const json::Value* amount = value.find("amount")) {
        if (!amount->isNumber() || !std::isfinite(amount->asNumber())) {
            error = "\"amount\" of \"" + name + "\" must be a finite number";
            return false;
        }
        slot.amount = static_cast<float>(amount->asNumber());
    }
    return true;
}

} // namespace

const char* materialChannelId(MaterialChannel channel) {
    return kChannelIds[static_cast<std::size_t>(channel)];
}

std::optional<MaterialChannel> materialChannelFromId(std::string_view id) {
    for (std::size_t i = 0; i < kMaterialChannelCount; ++i) {
        if (id == kChannelIds[i]) {
            return static_cast<MaterialChannel>(i);
        }
    }
    return std::nullopt;
}

bool isColourChannel(MaterialChannel channel) {
    return channel == MaterialChannel::Diffuse || channel == MaterialChannel::Specular ||
           channel == MaterialChannel::Emissive;
}

Material defaultMaterial() {
    Material material;
    material.channel(MaterialChannel::Diffuse).value = grey(0.45f);
    material.channel(MaterialChannel::Specular).value = grey(kDielectricF0);
    material.channel(MaterialChannel::Gloss).value = grey(0.45f);
    material.channel(MaterialChannel::Bump).value = grey(0.0f);
    material.channel(MaterialChannel::Bump).amount = 0.02f; // a fiftieth of a unit-sized model
    material.channel(MaterialChannel::Normal).value = grey(0.0f);
    material.channel(MaterialChannel::Reflection).value = grey(1.0f);
    material.channel(MaterialChannel::Emissive).value = grey(0.0f);
    return material;
}

ShadingInputs shadingInputs(const SpecGloss& material) {
    ShadingInputs inputs;
    inputs.f0 = material.specular;
    inputs.diffuseAlbedo = material.diffuse * (1.0f - std::min(1.0f, maxComponent(material.specular)));
    inputs.roughness = 1.0f - std::clamp(material.glossiness, 0.0f, 1.0f);
    return inputs;
}

SpecGloss toSpecGloss(const MetalRough& material) {
    const float m = std::clamp(material.metallic, 0.0f, 1.0f);
    SpecGloss result;
    result.specular = grey(kDielectricF0) * (1.0f - m) + material.baseColor * m;
    // glTF's diffuse albedo, divided by what shadingInputs will multiply it with again.
    const Vec3 albedo = material.baseColor * ((1.0f - kDielectricF0) * (1.0f - m));
    const float remaining = 1.0f - std::min(1.0f, maxComponent(result.specular));
    result.diffuse = remaining > 0.0f ? albedo / remaining : Vec3{};
    result.glossiness = 1.0f - std::clamp(material.roughness, 0.0f, 1.0f);
    return result;
}

MetalRough toMetalRough(const SpecGloss& material) {
    const ShadingInputs inputs = shadingInputs(material);
    const float metallic =
        solveMetallic(perceivedBrightness(inputs.diffuseAlbedo), perceivedBrightness(inputs.f0));
    constexpr float kTiny = 1e-6f;
    const Vec3 fromDiffuse =
        inputs.diffuseAlbedo / ((1.0f - kDielectricF0) * std::max(1.0f - metallic, kTiny));
    const Vec3 fromSpecular =
        (inputs.f0 - grey(kDielectricF0 * (1.0f - metallic))) / std::max(metallic, kTiny);
    const float t = metallic * metallic;
    const Vec3 blended = fromDiffuse * (1.0f - t) + fromSpecular * t;
    MetalRough result;
    result.baseColor = {std::clamp(blended.x, 0.0f, 1.0f), std::clamp(blended.y, 0.0f, 1.0f),
                        std::clamp(blended.z, 0.0f, 1.0f)};
    result.metallic = metallic;
    result.roughness = inputs.roughness;
    return result;
}

json::Value materialToJson(const Material& material) {
    json::Object channels;
    for (std::size_t i = 0; i < kMaterialChannelCount; ++i) {
        const auto channel = static_cast<MaterialChannel>(i);
        const MaterialChannelSlot& slot = material.channels[i];
        channels.emplace_back(materialChannelId(channel),
                              json::Object{
                                  {"enabled", slot.enabled},
                                  {"value", isColourChannel(channel) ? vecToJson(slot.value)
                                                                     : json::Value(double(slot.value.x))},
                                  {"texture", slot.texture},
                                  {"amount", double(slot.amount)},
                              });
    }
    return json::Object{
        {"format", std::string(kFormat)},  {"version", kMaterialFormatVersion},
        {"name", material.name},           {"normalFlipGreen", material.normalFlipGreen},
        {"channels", std::move(channels)},
    };
}

std::optional<Material> materialFromJson(const json::Value& document, std::string& error) {
    const json::Value* format = document.find("format");
    if (format == nullptr || !format->isString() || !json::isFormatName(format->asString(), kFormat)) {
        error = "not a material file (\"format\" must be \"cumadh-material\")";
        return std::nullopt;
    }
    const json::Value* version = document.find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() < 1 ||
        version->asNumber() > kMaterialFormatVersion ||
        std::floor(version->asNumber()) != version->asNumber()) {
        error = "unsupported material file version (this Cumadh reads version 1)";
        return std::nullopt;
    }
    Material material = defaultMaterial();
    if (const json::Value* name = document.find("name")) {
        if (!name->isString()) {
            error = "\"name\" must be a string";
            return std::nullopt;
        }
        material.name = name->asString();
    }
    if (const json::Value* flip = document.find("normalFlipGreen")) {
        if (!flip->isBool()) {
            error = "\"normalFlipGreen\" must be true or false";
            return std::nullopt;
        }
        material.normalFlipGreen = flip->asBool();
    }
    if (const json::Value* channels = document.find("channels")) {
        if (!channels->isObject()) {
            error = "\"channels\" must be an object";
            return std::nullopt;
        }
        for (const json::Member& member : channels->asObject()) {
            const std::optional<MaterialChannel> channel = materialChannelFromId(member.first);
            if (!channel) {
                error = "unknown channel \"" + member.first + "\"";
                return std::nullopt;
            }
            if (!readChannel(member.second, *channel, material.channel(*channel), error)) {
                return std::nullopt;
            }
        }
    }
    return material;
}

} // namespace cumadh
