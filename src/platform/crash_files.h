#pragma once

// The crash directory's housekeeping, shared by every OS's crash handler (crash_handler.h):
// the name the next crash file gets, and pruning old ones. Runs when the handler is
// installed, never in the handler itself.

#include <filesystem>
#include <string>

namespace cre::platform::detail {

// "<directory>/cre-<UTC yyyyMMdd-HHmmss>-<pid><extension>": names sort by time.
std::filesystem::path crashFilePath(const std::filesystem::path& directory, const char* extension);

// Creates `directory` and removes all but the newest `keep` crash files ("cre-*.dmp" and
// "cre-*.txt") in it. Errors are ignored: a crash file is a convenience.
void prepareCrashDirectory(const std::filesystem::path& directory, int keep);

} // namespace cre::platform::detail
