#include "io/image/udim.h"

#include "io/file_util.h"

#include <algorithm>
#include <system_error>

namespace cre::io {
namespace {

std::string utf8Name(const std::filesystem::path& path) {
    const std::u8string name = path.filename().u8string();
    return std::string(name.begin(), name.end());
}

std::filesystem::path fromUtf8(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

// The tile number spelled by four digits, or nothing.
std::optional<int> parseTile(std::string_view digits) {
    if (digits.size() != 4) {
        return std::nullopt;
    }
    int tile = 0;
    for (const char c : digits) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        tile = tile * 10 + (c - '0');
    }
    if (tile < kFirstUdim || tile > kLastUdim) {
        return std::nullopt;
    }
    return tile;
}

} // namespace

std::optional<int> udimTile(int u, int v) {
    if (u < 0 || u > 9 || v < 0 || v > (kLastUdim - kFirstUdim) / 10) {
        return std::nullopt;
    }
    const int tile = kFirstUdim + u + 10 * v;
    if (tile > kLastUdim) { // the last row stops at 9999 (u = 8)
        return std::nullopt;
    }
    return tile;
}

std::optional<UdimCoordinates> udimCoordinates(int tile) {
    if (tile < kFirstUdim || tile > kLastUdim) {
        return std::nullopt;
    }
    return UdimCoordinates{(tile - kFirstUdim) % 10, (tile - kFirstUdim) / 10};
}

bool isUdimPattern(const std::filesystem::path& pattern) {
    const std::string name = utf8Name(pattern);
    const std::size_t at = name.find(kUdimToken);
    return at != std::string::npos && name.find(kUdimToken, at + 1) == std::string::npos;
}

std::filesystem::path udimTilePath(const std::filesystem::path& pattern, int tile) {
    std::string name = utf8Name(pattern);
    name.replace(name.find(kUdimToken), kUdimToken.size(), std::to_string(tile));
    return pattern.parent_path() / fromUtf8(name);
}

std::optional<std::vector<UdimTileFile>> findUdimTiles(const std::filesystem::path& pattern,
                                                       std::string& error) {
    if (!isUdimPattern(pattern)) {
        error = detail::displayPath(pattern) + " does not name a UDIM tile set (its file name needs \"" +
                std::string(kUdimToken) + "\" once)";
        return std::nullopt;
    }
    const std::string name = utf8Name(pattern);
    const std::size_t at = name.find(kUdimToken);
    const std::string_view prefix = std::string_view(name).substr(0, at);
    const std::string_view suffix = std::string_view(name).substr(at + kUdimToken.size());

    const std::filesystem::path folder =
        pattern.has_parent_path() ? pattern.parent_path() : std::filesystem::path(".");
    std::error_code ec;
    std::filesystem::directory_iterator it(folder, ec);
    if (ec) {
        error = "cannot list " + detail::displayPath(folder) + ": " + ec.message();
        return std::nullopt;
    }
    std::vector<UdimTileFile> tiles;
    for (; it != std::filesystem::directory_iterator(); it.increment(ec)) {
        if (ec) {
            error = "cannot list " + detail::displayPath(folder) + ": " + ec.message();
            return std::nullopt;
        }
        std::error_code typeError;
        if (!it->is_regular_file(typeError)) {
            continue;
        }
        const std::string candidate = utf8Name(it->path());
        if (candidate.size() != prefix.size() + 4 + suffix.size() || !candidate.starts_with(prefix) ||
            !candidate.ends_with(suffix)) {
            continue;
        }
        if (const std::optional<int> tile = parseTile(std::string_view(candidate).substr(prefix.size(), 4))) {
            tiles.push_back({*tile, it->path()});
        }
    }
    std::sort(tiles.begin(), tiles.end(),
              [](const UdimTileFile& a, const UdimTileFile& b) { return a.tile < b.tile; });
    return tiles;
}

} // namespace cre::io
