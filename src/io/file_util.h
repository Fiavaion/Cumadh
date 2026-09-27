#pragma once

// File helpers shared by the readers and writers in cre_io.

#include <filesystem>
#include <string>

namespace cre::io::detail {

// The path as UTF-8, for error messages. path::string() would use the Windows code
// page and can throw for characters outside it.
std::string displayPath(const std::filesystem::path& path);

// Reads the whole file into `contents`. Returns an empty string on success, otherwise
// an error message naming the path.
std::string readWholeFile(const std::filesystem::path& path, std::string& contents);

} // namespace cre::io::detail
