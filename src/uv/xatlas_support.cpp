#include "uv/xatlas_support.h"

#include <spdlog/spdlog.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string_view>

namespace cumadh::uv {
namespace {

int printToLog(const char* format, ...) {
    char buffer[512];
    va_list arguments;
    va_start(arguments, format);
    const int written = std::vsnprintf(buffer, sizeof(buffer), format, arguments);
    va_end(arguments);
    std::string_view text(buffer);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    while (!text.empty() && (text.front() == '\r' || text.front() == ' ')) {
        text.remove_prefix(1);
    }
    if (!text.empty()) {
        spdlog::debug("xatlas: {}", text);
    }
    return written;
}

} // namespace

void routeXatlasMessages() {
    static std::once_flag once;
    std::call_once(once, [] { xatlas::SetPrint(&printToLog, false); });
}

} // namespace cumadh::uv
