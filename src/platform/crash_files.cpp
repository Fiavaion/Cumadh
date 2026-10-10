#include "platform/crash_files.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define CRE_GETPID _getpid
#else
#include <unistd.h>
#define CRE_GETPID getpid
#endif

namespace cre::platform::detail {

std::filesystem::path crashFilePath(const std::filesystem::path& directory, const char* extension) {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    char name[64];
    std::snprintf(name, sizeof(name), "cre-%04d%02d%02d-%02d%02d%02d-%d%s", utc.tm_year + 1900,
                  utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec,
                  static_cast<int>(CRE_GETPID()), extension);
    return directory / name;
}

void prepareCrashDirectory(const std::filesystem::path& directory, int keep) {
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec)) {
        const std::string name = entry.path().filename().string();
        const std::string extension = entry.path().extension().string();
        if (name.rfind("cre-", 0) == 0 && (extension == ".dmp" || extension == ".txt")) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end()); // oldest first: names start with the time
    const std::size_t kept = static_cast<std::size_t>(std::max(keep, 0));
    for (std::size_t i = 0; i + kept < files.size(); ++i) {
        std::filesystem::remove(files[i], ec);
    }
}

} // namespace cre::platform::detail
