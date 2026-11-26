#pragma once

// Temporary files for the io tests: unique names, and a helper that writes bytes.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>
#include <system_error>

namespace cumadh::test {

// A temp-file path no other test run (or build configuration running in parallel) uses.
// `extension` includes the dot, e.g. ".obj".
inline std::filesystem::path uniqueTempPath(std::string_view stem, std::string_view extension) {
    std::random_device device;
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() / (std::string(stem) + "_" + std::to_string(device()) +
                                                     "_" + std::to_string(ticks) + std::string(extension));
}

// Writes `bytes` to `path` exactly (binary mode). Returns false on failure.
inline bool writeFile(const std::filesystem::path& path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    return static_cast<bool>(file);
}

// Removes the file when the test ends, even if a REQUIRE fails first.
class TempFile {
  public:
    TempFile(std::string_view stem, std::string_view extension) : m_path(uniqueTempPath(stem, extension)) {}
    ~TempFile() {
        std::error_code ignored;
        std::filesystem::remove(m_path, ignored);
    }
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;

    const std::filesystem::path& path() const { return m_path; }

  private:
    std::filesystem::path m_path;
};

} // namespace cumadh::test
