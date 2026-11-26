#pragma once

// Making a written file's data durable before it takes another file's place: the project
// writer flushes its temporary file before renaming it over the .cumadh or autosave (review F1,
// ADR-028). Without it, a crash of the OS or a power cut soon after the rename can leave the
// renamed file with blocks that were never written, a torn copy that will not open.

#include <filesystem>
#include <string>

namespace cumadh::platform {

// Writes `path`'s data from the OS's cache to the disk (Windows FlushFileBuffers, macOS
// F_FULLFSYNC, else fsync). Returns an empty string, or why it failed.
std::string flushFileToDisk(const std::filesystem::path& path);

} // namespace cumadh::platform
