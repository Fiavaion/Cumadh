#include "platform/file_sync.h"

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

namespace cumadh::platform {

std::string flushFileToDisk(const std::filesystem::path& path) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        return std::string("cannot open it to flush it: ") + std::strerror(errno);
    }
    int result = -1;
#ifdef __APPLE__
    // macOS's fsync leaves the data in the drive's own cache; F_FULLFSYNC empties that too.
    // Some file systems (network shares) do not support it: fsync is the fallback.
    result = ::fcntl(fd, F_FULLFSYNC);
#endif
    if (result != 0) {
        result = ::fsync(fd);
    }
    const int flushError = errno;
    ::close(fd);
    return result == 0 ? std::string{}
                       : std::string("cannot flush it to the disk: ") + std::strerror(flushError);
}

} // namespace cumadh::platform
