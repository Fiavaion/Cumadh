#include "io/import.h"

#include "io/obj.h"

#include <algorithm>
#include <array>
#include <cctype>

namespace cre::io {
namespace {

ImportResult readObjFile(const std::filesystem::path& path) {
    ObjReadResult obj = loadObjFile(path);
    return ImportResult{std::move(obj.mesh), std::move(obj.error)};
}

constexpr std::array kFormats = {
    ImportFormat{".obj", "Wavefront OBJ", &readObjFile},
};

std::string lowerCase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

} // namespace

std::span<const ImportFormat> importFormats() { return kFormats; }

const ImportFormat* findImportFormat(const std::filesystem::path& path) {
    // Extensions are ASCII, so a UTF-8 byte-wise lower-casing is enough.
    const std::u8string ext8 = path.extension().u8string();
    const std::string extension = lowerCase(std::string(ext8.begin(), ext8.end()));
    for (const ImportFormat& format : kFormats) {
        if (format.extension == extension) {
            return &format;
        }
    }
    return nullptr;
}

ImportResult importMesh(const std::filesystem::path& path) {
    const ImportFormat* format = findImportFormat(path);
    if (format == nullptr) {
        const std::u8string ext8 = path.extension().u8string();
        ImportResult result;
        result.error = "unsupported file type '" + std::string(ext8.begin(), ext8.end()) + "'";
        return result;
    }
    return format->read(path);
}

} // namespace cre::io
