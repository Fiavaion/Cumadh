#pragma once

// Process-wide logging setup. Code everywhere logs through spdlog's default logger
// (spdlog::info, spdlog::warn, ...); this file only decides where the output goes.

#include <filesystem>

namespace cumadh::logging {

// Installs the default logger: coloured output on stderr, plus `logFile` when it is
// not empty (the parent directory is created if needed). The level defaults to info
// and can be overridden with the SPDLOG_LEVEL environment variable, e.g. SPDLOG_LEVEL=debug.
void init(const std::filesystem::path& logFile = {});

// Writes any buffered messages out. Safe to call before init().
void flush();

} // namespace cumadh::logging
