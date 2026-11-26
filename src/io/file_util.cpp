#include "io/file_util.h"

#include <fstream>
#include <system_error>

namespace cumadh::io::detail {

std::string displayPath(const std::filesystem::path& path) {
    const std::u8string utf8 = path.generic_u8string();
    return std::string(utf8.begin(), utf8.end());
}

std::string readWholeFile(const std::filesystem::path& path, std::string& contents) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return "cannot open " + displayPath(path);
    }
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        return "cannot read size of " + displayPath(path) + ": " + ec.message();
    }
    contents.assign(static_cast<std::size_t>(size), '\0');
    if (!file.read(contents.data(), static_cast<std::streamsize>(size))) {
        contents.clear();
        return "cannot read " + displayPath(path);
    }
    return {};
}

} // namespace cumadh::io::detail
