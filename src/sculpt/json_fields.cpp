#include "sculpt/json_fields.h"

#include <charconv>

namespace cumadh::sculpt {

std::string numberText(float value) {
    char buffer[32];
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, value);
    return std::string(buffer, result.ptr);
}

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

bool readString(const json::Value& object, std::string_view key, std::string& target, std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        return true;
    }
    if (!value->isString()) {
        error = "\"" + std::string(key) + "\" must be a string";
        return false;
    }
    target = value->asString();
    return true;
}

} // namespace cumadh::sculpt
