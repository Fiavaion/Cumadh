#include "sculpt/brush_preset.h"

#include "sculpt/json_number.h"

#include <charconv>

namespace cre::sculpt {
namespace {

constexpr std::string_view kFormat = "cre-brush-preset";
constexpr int kVersion = 1;

// A range limit as the user would type it ("0.01", not "0.010000").
std::string numberText(float value) {
    char buffer[32];
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, value);
    return std::string(buffer, result.ptr);
}

json::Value pressureToJson(const PressureMapping& mapping) {
    return json::Object{{"enabled", mapping.enabled}, {"curve", toJson(mapping.curve)}};
}

// Reads the optional number `key` of `object` into `target` if present. Fails unless it
// is a number in [low, high] (with `lowExclusive`, strictly above low).
bool readNumber(const json::Value& object, std::string_view key, float low, float high, bool lowExclusive,
                float& target, std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        return true;
    }
    if (!value->isNumber()) {
        error = "\"" + std::string(key) + "\" must be a number";
        return false;
    }
    const double number = value->asNumber();
    const bool aboveLow = lowExclusive ? number > low : number >= low;
    if (!aboveLow || number > high) {
        error = "\"" + std::string(key) + "\" must be " + (lowExclusive ? "above " : "from ") +
                numberText(low) + (lowExclusive ? " and at most " : " to ") + numberText(high);
        return false;
    }
    target = static_cast<float>(number);
    return true;
}

bool readBool(const json::Value& object, std::string_view key, bool& target, std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        return true;
    }
    if (!value->isBool()) {
        error = "\"" + std::string(key) + "\" must be true or false";
        return false;
    }
    target = value->asBool();
    return true;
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

} // namespace

json::Value toJson(const BrushPreset& preset) {
    return json::Object{
        {"format", std::string(kFormat)},
        {"version", kVersion},
        {"name", preset.name},
        {"size", shortestDecimal(preset.size)},
        {"strength", shortestDecimal(preset.strength)},
        {"falloff", toJson(preset.falloff)},
        {"spacing", shortestDecimal(preset.spacing)},
        {"steadyStroke", json::Object{{"enabled", preset.steadyStroke},
                                      {"distance", shortestDecimal(preset.steadyStrokeDistance)}}},
        {"smoothing", shortestDecimal(preset.smoothing)},
        {"sizeOnPressure", pressureToJson(preset.sizeOnPressure)},
        {"strengthOnPressure", pressureToJson(preset.strengthOnPressure)},
    };
}

std::string writeBrushPreset(const BrushPreset& preset) { return json::write(toJson(preset)); }

std::optional<BrushPreset> brushPresetFromJson(const json::Value& document, std::string& error) {
    if (!document.isObject()) {
        error = "a brush preset must be a JSON object";
        return std::nullopt;
    }
    const json::Value* format = document.find("format");
    if (format == nullptr || !format->isString() || format->asString() != kFormat) {
        error = "not a brush preset (\"format\" must be \"cre-brush-preset\")";
        return std::nullopt;
    }
    const json::Value* version = document.find("version");
    if (version == nullptr || !version->isNumber() || version->asNumber() != kVersion) {
        error = "unsupported brush preset version (expected 1)";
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
    return preset;
}

std::optional<BrushPreset> parseBrushPreset(std::string_view jsonText, std::string& error) {
    std::optional<json::Value> document = json::parse(jsonText, error);
    if (!document) {
        return std::nullopt;
    }
    return brushPresetFromJson(*document, error);
}

} // namespace cre::sculpt
