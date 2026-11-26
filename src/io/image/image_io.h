#pragma once

// Reading and writing image files: EXR, TIFF, PNG and JPEG through OpenImageIO
// (PRD M4 "EXR/TIFF/PNG"; RESEARCH §3.9 "Maps: EXR (32f), TIFF (16/32), PNG (8/16)";
// ARCHITECTURE ADR-015).
//
// OpenImageIO stays inside this file's .cpp: no header of cumadh_io names it, and the core
// and the engines never include it (a ctest checks their sources), so bake and paint
// hand a core Image (core/image/image.h) to these functions.
//
// Formats, chosen by the file's extension (case-insensitive) when writing; any of them
// is recognised by its content when reading:
//   .exr          32-bit float or half samples (ImageWriteOptions::exrPixel), ZIP or PIZ
//                 compression (both lossless). Integer images are written as their
//                 [0, 1] values.
//   .tif, .tiff   8-bit, 16-bit or 32-bit float samples, as the image holds them; ZIP
//                 (deflate) compression.
//   .png          8-bit or 16-bit samples, as the image holds them; a float image is
//                 refused (convert it first: Image::converted).
//   .jpg, .jpeg   8-bit, 1 or 3 channels; lossy (quality 95).
// What a read returns: 8-bit and 16-bit files as UInt8 and UInt16 images, everything
// else (half, float, 32-bit integers) as Float32, with the file's channels (1-4; files
// with more are refused).
//
// Samples are stored as they are: colour is never multiplied or divided by alpha
// (OpenImageIO's default for PNG and TIFF), and nothing converts between colour spaces.
//
// Colour space. Written as each format records it: PNG an sRGB chunk or a gamma of 1.0,
// EXR a colorInteropID ("srgb_rec709_scene", "lin_rec709_scene"), TIFF the EXIF sRGB
// flag (TIFF has no linear tag). Read from the file's tag where it has one; a file
// without one counts as linear if it holds floats (EXR, float TIFF) and as sRGB if it
// holds 8-bit or 16-bit integers, the conventions of the tools that write them. So an
// integer TIFF tagged linear reads back as sRGB: write linear data as EXR or float TIFF.
//
// Errors are returned as messages naming the file: a missing or unreadable file, an
// unknown format, a corrupt or truncated one, a size Image refuses, a write that
// fails. A write goes to "<path>.tmp" first and is renamed over `path` only when
// complete, so a failed write never leaves half a file under the real name.

#include "core/image/image.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cumadh::io {

enum class ExrPixel { Half, Float };
enum class ExrCompression { Zip, Piz };

struct ImageWriteOptions {
    ExrPixel exrPixel = ExrPixel::Float;
    ExrCompression exrCompression = ExrCompression::Zip;
};

struct ImageReadResult {
    Image image;
    std::string error; // empty on success; otherwise a message a user can act on

    bool ok() const { return error.empty(); }
};

// Whether `path`'s extension is one writeImage knows.
bool isImageFileExtension(const std::filesystem::path& path);

ImageReadResult readImage(const std::filesystem::path& path);

// The channel count `path`'s header gives (1 grey, 3 RGB, 4 RGBA), read without its
// pixels; 0 if the file is not there or cannot be read as an image.
int readImageChannelCount(const std::filesystem::path& path);

// Writes `image` to `path`. Returns an empty string on success, otherwise an error.
std::string writeImage(const std::filesystem::path& path, const Image& image,
                       const ImageWriteOptions& options = {});

// The same in memory, for images kept inside another file (the .cumadh project, ADR-020):
// `name`'s extension chooses the format, as a path's does above, and names it in
// messages. EXR and PNG support this; the others may refuse.
std::string encodeImage(const std::filesystem::path& name, const Image& image, std::vector<uint8_t>& bytes,
                        const ImageWriteOptions& options = {});
// `expected`: the width and height the caller needs (a paint layer's tile side). An image
// whose header says otherwise is refused before any pixel memory is allocated, so a few
// bytes of header cannot claim gigabytes (M4 review F1).
struct ImageExtent {
    int width = 0;
    int height = 0;
};
ImageReadResult decodeImage(const std::filesystem::path& name, std::span<const uint8_t> bytes,
                            std::optional<ImageExtent> expected = std::nullopt);

} // namespace cumadh::io
