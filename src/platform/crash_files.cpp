#include "platform/crash_files.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define CUMADH_GETPID _getpid
#else
#include <unistd.h>
#define CUMADH_GETPID getpid
#endif

namespace cumadh::platform::detail {
namespace {

constexpr std::string_view kPrefix = "cumadh-";

// The run of digits at `at` in `text`, and where it ends.
std::pair<std::string_view, std::size_t> digitsAt(std::string_view text, std::size_t at) {
    std::size_t end = at;
    while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])) != 0) {
        ++end;
    }
    return {text.substr(at, end - at), end};
}

// The crash files in `directory` with their numbers, lowest first.
std::vector<std::pair<uint64_t, std::filesystem::path>>
numberedCrashFiles(const std::filesystem::path& directory) {
    std::vector<std::pair<uint64_t, std::filesystem::path>> files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        if (const std::optional<uint64_t> sequence = crashSequence(entry.path().filename().string())) {
            files.emplace_back(*sequence, entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

} // namespace

std::optional<uint64_t> crashSequence(const std::string& fileName) {
    const std::string_view name = fileName;
    const bool crashExtension = name.ends_with(".dmp") || name.ends_with(".txt");
    if (!name.starts_with(kPrefix) || !crashExtension) {
        return std::nullopt;
    }
    const auto [first, firstEnd] = digitsAt(name, kPrefix.size());
    if (first.empty() || firstEnd >= name.size() || name[firstEnd] != '-') {
        return std::nullopt;
    }
    // Before numbering: "cumadh-<yyyyMMdd>-<HHmmss>-<pid>" (eight digits, then six).
    if (first.size() == 8) {
        const auto [second, secondEnd] = digitsAt(name, firstEnd + 1);
        if (second.size() == 6 && secondEnd < name.size() && name[secondEnd] == '-') {
            return 0;
        }
    }
    if (first.size() > 18) {
        return std::nullopt; // not a number this code wrote
    }
    uint64_t sequence = 0;
    for (const char digit : first) {
        sequence = sequence * 10 + static_cast<uint64_t>(digit - '0');
    }
    return sequence;
}

std::filesystem::path crashFilePath(const std::filesystem::path& directory, const char* extension) {
    const std::vector<std::pair<uint64_t, std::filesystem::path>> files = numberedCrashFiles(directory);
    const uint64_t next = files.empty() ? 1 : files.back().first + 1;
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char name[96];
    std::snprintf(name, sizeof(name), "cumadh-%06llu-%04d%02d%02d-%02d%02d%02d-%d%s",
                  static_cast<unsigned long long>(next), utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                  utc.tm_hour, utc.tm_min, utc.tm_sec, static_cast<int>(CUMADH_GETPID()), extension);
    return directory / name;
}

void prepareCrashDirectory(const std::filesystem::path& directory, int keep) {
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    const std::vector<std::pair<uint64_t, std::filesystem::path>> files = numberedCrashFiles(directory);
    const std::size_t kept = static_cast<std::size_t>(std::max(keep, 0));
    for (std::size_t i = 0; i + kept < files.size(); ++i) {
        std::filesystem::remove(files[i].second, ec);
    }
}

} // namespace cumadh::platform::detail
