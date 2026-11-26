#pragma once

// The "format" names of Cumadh's own files ("cumadh-hotkeys", "cumadh-project", ...).
//
// Cumadh was called Cré until 2026-11-25 (ARCHITECTURE ADR-033). The files it wrote then
// name their format "cre-<kind>"; they must still read (PRD D11 "never break backward
// reads"), so every reader compares with isFormatName, never with ==. Writers always
// write the current name.

#include <string_view>

namespace cumadh::json {

inline constexpr std::string_view kFormatPrefix = "cumadh-";
inline constexpr std::string_view kLegacyFormatPrefix = "cre-";

// True when `name` is `format` (a "cumadh-<kind>" name) or the same kind's pre-rename
// "cre-<kind>" spelling.
inline bool isFormatName(std::string_view name, std::string_view format) {
    if (name == format) {
        return true;
    }
    if (!format.starts_with(kFormatPrefix) || !name.starts_with(kLegacyFormatPrefix)) {
        return false;
    }
    return name.substr(kLegacyFormatPrefix.size()) == format.substr(kFormatPrefix.size());
}

} // namespace cumadh::json
