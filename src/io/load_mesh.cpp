#include "io/load_mesh.h"

#include "io/fbx.h"
#include "io/file_util.h"
#include "io/obj.h"
#include "io/ply.h"
#include "io/stl.h"

#include <string>

namespace cre::io {
namespace {

constexpr std::string_view kExtensions[] = {".obj", ".ply", ".stl", ".fbx"};

// ASCII-only lower-casing: extensions we recognise are ASCII, and anything else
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

std::span<const std::string_view> supportedMeshExtensions() { return kExtensions; }

MeshReadResult loadMesh(const std::filesystem::path& path) {
    const std::string extension = lowerAscii(path.extension().u8string());
    if (extension == ".obj") {
        return loadObjFile(path);
    }
    if (extension == ".ply") {
        return loadPlyFile(path);
    }
    if (extension == ".stl") {
        return loadStlFile(path);
    }
    if (extension == ".fbx") {
        return loadFbxFile(path);
    }
    return MeshReadResult{Mesh{}, "unsupported mesh file type '" + extension +
                                      "' (expected .obj, .ply, .stl or .fbx): " + detail::displayPath(path)};
}

} // namespace cre::io
