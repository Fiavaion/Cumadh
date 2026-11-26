#include "platform/file_sync.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <system_error>

namespace cumadh::platform {

std::string flushFileToDisk(const std::filesystem::path& path) {
    // FlushFileBuffers needs a handle with write access; it writes every cached block of the
    // file, whichever handle wrote it.
    HANDLE file =
        CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return "cannot open it to flush it: " +
               std::system_category().message(static_cast<int>(GetLastError()));
    }
    std::string error;
    if (!FlushFileBuffers(file)) {
        error = "cannot flush it to the disk: " +
                std::system_category().message(static_cast<int>(GetLastError()));
    }
    CloseHandle(file);
    return error;
}

} // namespace cumadh::platform
