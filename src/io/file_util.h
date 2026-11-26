#pragma once

// File helpers shared by the readers and writers in cumadh_io.

#include "core/math/vec.h"

#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>

namespace cumadh::io::detail {

// The path as UTF-8, for error messages. path::string() would use the Windows code
// page and can throw for characters outside it.
std::string displayPath(const std::filesystem::path& path);

// Reads the whole file into `contents`. Returns an empty string on success, otherwise
// an error message naming the path.
std::string readWholeFile(const std::filesystem::path& path, std::string& contents);

// Positions must be finite floats: one infinity or NaN (written as "inf" or "nan", or a
// number beyond the float range) makes the bounds and so the camera unusable.
inline bool isFinitePosition(const Vec3& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline constexpr std::string_view kNonFinitePosition =
    "a vertex position is not a finite number (infinity, NaN, or beyond the range of a 32-bit float)";

} // namespace cumadh::io::detail
