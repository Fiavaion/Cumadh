#include "core/log/log.h"

#include <spdlog/cfg/env.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <exception>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

namespace cumadh::logging {

void init(const std::filesystem::path& logFile) {
    std::vector<spdlog::sink_ptr> sinks;
    sinks.push_back(std::make_shared<spdlog::sinks::stderr_color_sink_mt>());

    std::string fileError;
    if (!logFile.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(logFile.parent_path(), ec);
        try {
            const bool truncate = true; // one log per session
            // path::string() can throw on Windows if the path has characters outside the
            // active code page; that lands in the same catch as a failed open.
            sinks.push_back(std::make_shared<spdlog::sinks::basic_file_sink_mt>(logFile.string(), truncate));
        } catch (const std::exception& e) {
            fileError = e.what(); // keep going with stderr only
        }
    }

    auto logger = std::make_shared<spdlog::logger>("cumadh", sinks.begin(), sinks.end());
    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");
    logger->flush_on(spdlog::level::warn);
    spdlog::set_default_logger(logger);
    spdlog::set_level(spdlog::level::info);
    spdlog::cfg::load_env_levels();

    if (!fileError.empty()) {
        spdlog::warn("Could not open the log file, logging to stderr only: {}", fileError);
    }
}

void flush() {
    if (auto logger = spdlog::default_logger()) {
        logger->flush();
    }
}

} // namespace cumadh::logging
