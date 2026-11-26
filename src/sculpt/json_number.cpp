#include "sculpt/json_number.h"

#include "core/json/json.h"

#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace cumadh::sculpt {

double shortestDecimal(float value) {
    if (!std::isfinite(value)) {
        return static_cast<double>(value); // callers validate first; nothing to shorten
    }
    // std::to_chars without a precision writes the fewest digits that read back as the
    // same float, and ignores the C locale (LESSON-BUG-004). The JSON reader then turns
    // that decimal into a double exactly as it would when reading the file.
    char buffer[32];
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, value);
    std::string error;
    const std::optional<json::Value> parsed = json::parse(std::string_view(buffer, result.ptr), error);
    return parsed && parsed->isNumber() ? parsed->asNumber() : static_cast<double>(value);
}

} // namespace cumadh::sculpt
