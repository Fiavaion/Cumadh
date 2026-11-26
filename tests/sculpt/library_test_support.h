#pragma once

// A temporary folder for the library tests, removed with everything in it when the
// test ends (even if a REQUIRE fails first).

#include "io/temp_file.h"

#include <filesystem>
#include <string_view>
#include <system_error>

namespace cumadh::test {

class TempFolder {
  public:
    explicit TempFolder(std::string_view stem) : m_path(uniqueTempPath(stem, "")) {
        std::filesystem::create_directories(m_path);
    }
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;

    const std::filesystem::path& path() const { return m_path; }

  private:
    std::filesystem::path m_path;
};

} // namespace cumadh::test
