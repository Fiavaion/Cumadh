#include "sculpt/brush_preset.h"

#include "core/json/format_name.h"
#include "sculpt/json_fields.h"
#include "sculpt/json_number.h"
#include "sculpt/ops/brush_op.h"

#include <algorithm>
#include <cctype>

namespace cumadh::sculpt {
namespace {

constexpr std::string_view kFormat = "cumadh-brush-preset";
constexpr int kVersion = 2;

json::Value pressureToJson(const PressureMapping& mapping) {
    return json::Object{{"enabled", mapping.enabled}, {"curve", toJson(mapping.curve)}};
}

bool readCurve(const json::Value& object, std::string_view key, FalloffCurve& target, std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        return true;
    }
    std::optional<FalloffCurve> curve = falloffCurveFromJson(*value, error);
    if (!curve) {
        error = "\"" + std::string(key) + "\": " + error;
        return false;
    }
    target = *curve;
    return true;
}

// {"enabled": bool, "curve": [...]}, both optional.
bool readPressure(const json::Value& object, std::string_view key, PressureMapping& target,
                  std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        return true;
    }
    if (!value->isObject()) {
        error = "\"" + std::string(key) + "\" must be an object";
        return false;
    }
    if (!readBool(*value, "enabled", target.enabled, error) ||
        !readCurve(*value, "curve", target.curve, error)) {
        error = "\"" + std::string(key) + "\": " + error;
        return false;
    }
    return true;
}

bool knownBrush(std::string_view id) {
    for (std::size_t i = 0; i < kBrushKindCount; ++i) {
        if (brushId(static_cast<BrushKind>(i)) == id) {
            return true;
        }
    }
    return false;
}

bool equalIgnoringCase(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

// Version 1 -> 2: the brush whose default preset has the preset's name (brush_preset.h).
std::string brushForVersion1(std::string_view name) {
    for (std::size_t i = 0; i < kBrushKindCount; ++i) {
        const auto kind = static_cast<BrushKind>(i);
        if (equalIgnoringCase(defaultBrushPreset(kind).name, name)) {
            return std::string(brushId(kind));
        }
    }
    return std::string(brushId(BrushKind::Sculpt));
}

// The members version 2 added: "brush", "stamp", "stencil".
bool readVersion2Members(const json::Value& document, BrushPreset& preset, std::string& error) {
    if (!readString(document, "brush", preset.brush, error)) {
        return false;
    }
    if (!knownBrush(preset.brush)) {
        error = "\"brush\": unknown brush \"" + preset.brush + "\"";
        return false;
    }
    if (const json::Value* stamp = document.find("stamp");
        stamp != nullptr && !readStampOptions(*stamp, preset.stamp, error)) {
        error = "\"stamp\": " + error;
        return false;
    }
    if (const json::Value* stencil = document.find("stencil");
        stencil != nullptr && !readStencilOptions(*stencil, preset.stencil, error)) {
        error = "\"stencil\": " + error;
        return false;
    }
    return true;
}

} // namespace

float effectiveSpacing(const BrushPreset& preset) {
    return preset.stamp.enabled && preset.stamp.overrideSpacing ? preset.stamp.spacing : preset.spacing;
}

json::Value toJson(const BrushPreset& preset) {
    return json::Object{
        {"format", std::string(kFormat)},
        {"version", kVersion},
        {"name", preset.name},
        {"brush", preset.brush},
        {"size", shortestDecimal(preset.size)},
        {"strength", shortestDecimal(preset.strength)},
        {"falloff", toJson(preset.falloff)},
        {"spacing", shortestDecimal(preset.spacing)},
        {"steadyStroke", json::Object{{"enabled", preset.steadyStroke},
                                      {"distance", shortestDecimal(preset.steadyStrokeDistance)}}},
        {"smoothing", shortestDecimal(preset.smoothing)},
        {"sizeOnPressure", pressureToJson(preset.sizeOnPressure)},
        {"strengthOnPressure", pressureToJson(preset.strengthOnPressure)},
        {"stamp", toJson(preset.stamp)},
        {"stencil", toJson(preset.stencil)},
    };
}

std::string writeBrushPreset(const BrushPreset& preset) { return json::write(toJson(preset)); }

std::optional<BrushPreset> brushPresetFromJson(const json::Value& document, std::string& error) {
    if (!document.isObject()) {
        error = "a brush preset must be a JSON object";
        return std::nullopt;
    }
    const json::Value* format = document.find("format");
    if (format == nullptr || !format->isString() || !json::isFormatName(format->asString(), kFormat)) {
        error = "not a brush preset (\"format\" must be \"cumadh-brush-preset\")";
        return std::nullopt;
    }
    const json::Value* version = document.find("version");
    if (version == nullptr || !version->isNumber() ||
        (version->asNumber() != 1 && version->asNumber() != 2)) {
        error = "unsupported brush preset version (expected 1 or 2)";
        return std::nullopt;
    }
    const json::Value* name = document.find("name");
    if (name == nullptr || !name->isString() || name->asString().empty()) {
        error = "\"name\" must be a non-empty string";
        return std::nullopt;
    }

    BrushPreset preset;
    preset.name = name->asString();
    if (!readNumber(document, "size", 0.0f, BrushPreset::kMaxSize, true, preset.size, error) ||
        !readNumber(document, "strength", 0.0f, 100.0f, false, preset.strength, error) ||
        !readCurve(document, "falloff", preset.falloff, error) ||
        !readNumber(document, "spacing", BrushPreset::kMinSpacing, BrushPreset::kMaxSpacing, false,
                    preset.spacing, error) ||
        !readNumber(document, "smoothing", 0.0f, BrushPreset::kMaxSmoothing, false, preset.smoothing,
                    error) ||
        !readPressure(document, "sizeOnPressure", preset.sizeOnPressure, error) ||
        !readPressure(document, "strengthOnPressure", preset.strengthOnPressure, error)) {
        return std::nullopt;
    }
    if (const json::Value* steady = document.find("steadyStroke"); steady != nullptr) {
        if (!steady->isObject()) {
            error = "\"steadyStroke\" must be an object";
            return std::nullopt;
        }
        if (!readBool(*steady, "enabled", preset.steadyStroke, error) ||
            !readNumber(*steady, "distance", 0.0f, BrushPreset::kMaxSteadyStrokeDistance, false,
                        preset.steadyStrokeDistance, error)) {
            error = "\"steadyStroke\": " + error;
            return std::nullopt;
        }
    }
    if (version->asNumber() == 1) {
        preset.brush = brushForVersion1(preset.name);
    } else if (!readVersion2Members(document, preset, error)) {
        return std::nullopt;
    }
    return preset;
}

std::optional<BrushPreset> parseBrushPreset(std::string_view jsonText, std::string& error) {
    std::optional<json::Value> document = json::parse(jsonText, error);
    if (!document) {
        return std::nullopt;
    }
    return brushPresetFromJson(*document, error);
}

} // namespace cumadh::sculpt
