#include "io/import.h"

#include "io/fbx.h"
#include "io/file_util.h"
#include "io/obj.h"
#include "io/ply.h"
#include "io/stl.h"

#include <algorithm>
#include <array>
#include <new>
#include <string>
#include <utility>

namespace cumadh::io {
namespace {

// Adapts a single-mesh reader (OBJ, PLY, STL) to a scene of one object.
template <MeshReadResult (*Load)(const std::filesystem::path&)>
SceneReadResult readSingleObject(const std::filesystem::path& path) {
    MeshReadResult read = Load(path);
    SceneReadResult result;
    result.error = std::move(read.error);
    if (result.ok()) {
        result.scene.objects.push_back(SceneObject{objectNameForFile(path), std::move(read.mesh), true});
    }
    return result;
}

constexpr std::array kFormats = {
    ImportFormat{".obj", "Wavefront OBJ", &readSingleObject<&loadObjFile>, false},
    ImportFormat{".fbx", "Autodesk FBX", &loadFbxFile, true},
    ImportFormat{".ply", "Stanford PLY", &readSingleObject<&loadPlyFile>, false},
    ImportFormat{".stl", "STL", &readSingleObject<&loadStlFile>, false},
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

SceneReadResult failure(std::string message) {
    SceneReadResult result;
    result.error = std::move(message);
    return result;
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

std::string objectNameForFile(const std::filesystem::path& path) {
    const std::u8string stem = path.stem().u8string();
    return stem.empty() ? std::string("mesh") : std::string(stem.begin(), stem.end());
}

SceneReadResult importScene(const std::filesystem::path& path, const ImportOptions& options) {
    const ImportFormat* format = findImportFormat(path);
    if (format == nullptr) {
        return failure("unsupported mesh file type '" + lowerAscii(path.extension().u8string()) +
                       "' (expected .obj, .fbx, .ply or .stl): " + detail::displayPath(path));
    }
    // Readers reserve memory from the counts in a file's header (bounded by the file's
    // size, but a large honest file can still exceed what the machine has); running out
    // is a failed import, not a crash.
    try {
        SceneReadResult result = format->read(path);
        if (result.ok() && std::none_of(result.scene.objects.begin(), result.scene.objects.end(),
                                        [](const SceneObject& o) { return o.mesh.base().faceCount() > 0; })) {
            // The callers name the file; this says why in words a student can act on.
            return failure(
                "it holds no polygons, so there is nothing to sculpt: it is empty, holds only points, "
                "or is not a " +
                std::string(format->name) + " file");
        }
        if (!result.ok() || !options.combineObjects || result.scene.objects.size() < 2) {
            return result;
        }
        switch (combineObjects(result.scene, objectNameForFile(path))) {
        case IndexFit::Fits: return result;
        case IndexFit::TooManyVertices:
            return failure("the objects in " + detail::displayPath(path) +
                           " together have too many vertices to combine into one mesh (2^32 or more)");
        case IndexFit::TooManyCorners:
            return failure("the objects in " + detail::displayPath(path) +
                           " together have too many face corners to combine into one mesh (2^32 or more)");
        }
        return result;
    } catch (const std::bad_alloc&) {
        return failure("not enough memory to import " + detail::displayPath(path));
    }
}

} // namespace cumadh::io
