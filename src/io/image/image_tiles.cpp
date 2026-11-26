#include "io/image/image_tiles.h"

#include "io/file_util.h"
#include "io/image/image_io.h"
#include "io/image/udim.h"

#include <OpenImageIO/imageio.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

namespace cumadh::io {
namespace {

struct TileFile {
    int udim = kFirstUdim;
    std::filesystem::path path;
};

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// The bytes the image in `path` will take once read (image_io.h: 8 and 16-bit samples
// stay integers, any other type becomes a float), from its header alone; nothing with
// `error` set if the file cannot be opened.
std::optional<uint64_t> sampleBytes(const std::filesystem::path& path, std::string& error) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        error = "cannot open " + detail::displayPath(path) + ": no such file";
        return std::nullopt;
    }
    std::unique_ptr<OIIO::ImageInput> input = OIIO::ImageInput::open(utf8(path));
    if (!input) {
        const std::string why = OIIO::geterror();
        error = "cannot read " + detail::displayPath(path) + ": " + (why.empty() ? "no reason given" : why);
        return std::nullopt;
    }
    const OIIO::ImageSpec& spec = input->spec();
    uint64_t perSample = 1;
    const auto widen = [&perSample](const OIIO::TypeDesc& type) {
        perSample = std::max<uint64_t>(perSample, type == OIIO::TypeDesc::UINT8    ? 1
                                                  : type == OIIO::TypeDesc::UINT16 ? 2
                                                                                   : 4);
    };
    widen(spec.format);
    for (const OIIO::TypeDesc& channel : spec.channelformats) {
        widen(channel);
    }
    const uint64_t bytes = uint64_t(std::max(spec.width, 0)) * uint64_t(std::max(spec.height, 0)) *
                           uint64_t(std::max(spec.nchannels, 0)) * uint64_t(std::max(spec.depth, 1)) *
                           perSample;
    input->close();
    (void)input->geterror(); // a pending error must be taken, or OpenImageIO reports it at exit
    return bytes;
}

std::string mebibytes(uint64_t bytes) { return std::to_string((bytes + (1u << 20) - 1) >> 20) + " MiB"; }

} // namespace

ImageTilesResult readImageTiles(const std::filesystem::path& path, uint64_t byteBudget) {
    ImageTilesResult result;
    std::vector<TileFile> files;
    if (isUdimPattern(path)) {
        const std::optional<std::vector<UdimTileFile>> found = findUdimTiles(path, result.error);
        if (!found) {
            return result;
        }
        if (found->empty()) {
            result.error = "no tile of " + detail::displayPath(path) + " was found";
            return result;
        }
        for (const UdimTileFile& tile : *found) {
            files.push_back({tile.tile, tile.path});
        }
    } else {
        files.push_back({kFirstUdim, path});
    }

    for (const TileFile& file : files) {
        const std::optional<uint64_t> bytes = sampleBytes(file.path, result.error);
        if (!bytes) {
            return result;
        }
        result.bytes += *bytes;
    }
    if (result.bytes > byteBudget) {
        result.error = "the map needs " + mebibytes(result.bytes) + " of memory, more than the " +
                       mebibytes(byteBudget) + " allowed for it; use smaller or fewer tiles";
        return result;
    }

    for (const TileFile& file : files) {
        ImageReadResult read = readImage(file.path);
        if (!read.ok()) {
            result.error = std::move(read.error);
            result.tiles.clear();
            return result;
        }
        result.tiles.push_back({file.udim, std::move(read.image)});
    }
    return result;
}

} // namespace cumadh::io
