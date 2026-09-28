#include "io/import.h"

#include "io/fbx.h"
#include "io/file_util.h"
#include "io/obj.h"
#include "io/ply.h"
#include "io/stl.h"

#include <array>
#include <new>
#include <string>

namespace cre::io {
namespace {

constexpr std::array kFormats = {
    ImportFormat{".obj", "Wavefront OBJ", &loadObjFile},
    ImportFormat{".fbx", "Autodesk FBX", &loadFbxFile},
    ImportFormat{".ply", "Stanford PLY", &loadPlyFile},
    ImportFormat{".stl", "STL", &loadStlFile},
};

// ASCII-only lower-casing: every extension we recognise is ASCII, and anything else
// must stay byte-for-byte so it cannot accidentally match.
std::string lowerAscii(std::u8string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char8_t c : text) {
        out += (c >= u8'A' && c <= u8'Z') ? static_cast<char>(c - u8'A' + u8'a') : static_cast<char>(c);
    }
    return out;
}

} // namespace

std::span<const ImportFormat> importFormats() { return kFormats; }

const ImportFormat* findImportFormat(const std::filesystem::path& path) {
    const std::string extension = lowerAscii(path.extension().u8string());
    for (const ImportFormat& format : kFormats) {
        if (format.extension == extension) {
            return &format;
        }
    }
    return nullptr;
}

MeshReadResult importMesh(const std::filesystem::path& path) {
    const ImportFormat* format = findImportFormat(path);
    if (format == nullptr) {
        return MeshReadResult{Mesh{},
                              "unsupported mesh file type '" + lowerAscii(path.extension().u8string()) +
                                  "' (expected .obj, .fbx, .ply or .stl): " + detail::displayPath(path)};
    }
    // Readers reserve memory from the counts in a file's header (bounded by the file's
    // size, but a large honest file can still exceed what the machine has); running out
    // is a failed import, not a crash.
    try {
        return format->read(path);
    } catch (const std::bad_alloc&) {
        return MeshReadResult{Mesh{}, "not enough memory to import " + detail::displayPath(path)};
    }
}

} // namespace cre::io
