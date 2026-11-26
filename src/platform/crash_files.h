#pragma once

// The crash directory's housekeeping, shared by every OS's crash handler (crash_handler.h):
// the name the next crash file gets, and pruning old ones. Runs when the handler is
// installed, never in the handler itself.
//
// Files are numbered, as autosaves are (LESSON-BUG-011): the order that decides which are
// pruned is the number's, never the clock's, which can step back (this desktop's did, an
// hour, on 2026-10-09) and would have made the newest file look the oldest. The UTC time in
// the name is only for people reading the folder.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace cumadh::platform::detail {

// "<directory>/cumadh-<sequence>-<UTC yyyyMMdd-HHmmss>-<pid><extension>", the sequence (six or
// more digits) one more than the highest crash file's in `directory`.
std::filesystem::path crashFilePath(const std::filesystem::path& directory, const char* extension);

// The sequence number in a crash file's name: 0 for a file named before numbering
// ("cumadh-<yyyyMMdd>-<HHmmss>-<pid>", so the oldest), none if `fileName` is not a crash file
// ("cumadh-*.dmp" or "cumadh-*.txt").
std::optional<uint64_t> crashSequence(const std::string& fileName);

// Creates `directory` and removes all but the `keep` crash files with the highest numbers
// (ties, two processes started at once, broken by name). Errors are ignored: a crash file is
// a convenience.
void prepareCrashDirectory(const std::filesystem::path& directory, int keep);

} // namespace cumadh::platform::detail
