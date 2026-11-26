#pragma once

// Reading the optional members of a sculpt settings object (brush presets, their stamp
// and stencil blocks, the library indexes). Each reader leaves `target` alone when the
// member is absent, sets it when the member is valid, and otherwise fails with a
// user-readable `error` that names the member.

#include "core/json/json.h"

#include <string>
#include <string_view>

namespace cumadh::sculpt {

// A range limit as the user would type it ("0.01", not "0.010000").
std::string numberText(float value);

// A number in [low, high] (with `lowExclusive`, strictly above low).
bool readNumber(const json::Value& object, std::string_view key, float low, float high, bool lowExclusive,
                float& target, std::string& error);
bool readBool(const json::Value& object, std::string_view key, bool& target, std::string& error);
// A string (any, including empty).
bool readString(const json::Value& object, std::string_view key, std::string& target, std::string& error);

} // namespace cumadh::sculpt
