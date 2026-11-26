#pragma once

// Stamp and stencil libraries (MUDBOX_PARITY §5 "Library panel of image alphas
// (PNG/TIFF/EXR greyscale); user folders").
//
// A library is a folder of greyscale images. The images are decoded by the app layer
// (the core links no image codec); this file only says which images a folder holds,
// under which names, with which descriptions and tags.
//
// A folder may carry an index, `index.json`:
//
//   {
//     "format": "cumadh-alpha-library", "version": 1,
//     "kind": "stamp",                       // or "stencil"
//     "entries": [
//       { "name": "Round Soft", "file": "round_soft.png",
//         "description": "A round alpha with a soft edge.", "tags": ["basic", "soft"] }
//     ]
//   }
//
// Names must be unique and non-empty; "file" must be a plain file name in the folder
// (no directory part) ending in .png, .tif, .tiff or .exr. The entries keep the index's
// order (the order the panel shows). A user folder without an index is read by listing
// its images: each is named after its file name without the extension, with no
// description or tags, sorted by file name.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cumadh::sculpt {

enum class AlphaKind { Stamp, Stencil };

struct AlphaEntry {
    std::string name;
    std::filesystem::path file; // the folder joined with the index's file name
    std::string description;
    std::vector<std::string> tags;
};

struct AlphaLibrary {
    AlphaKind kind = AlphaKind::Stamp;
    std::vector<AlphaEntry> entries;

    // The entry called `name`, or nullptr.
    const AlphaEntry* find(std::string_view name) const;
};

// True for the image files a library holds (.png, .tif, .tiff, .exr, any case).
bool isAlphaImageFile(const std::filesystem::path& file);

// Parses an index read from `folder`. Fails with `error` on a malformed index.
std::optional<AlphaLibrary> parseAlphaLibraryIndex(std::string_view text, const std::filesystem::path& folder,
                                                   std::string& error);

// Reads `folder`: its index.json if it has one (whose entries must all exist), otherwise
// a listing of its images as a library of `kindWithoutIndex`.
std::optional<AlphaLibrary> loadAlphaFolder(const std::filesystem::path& folder, AlphaKind kindWithoutIndex,
                                            std::string& error);

} // namespace cumadh::sculpt
