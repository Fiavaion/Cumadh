#include "io/image/image_io.h"

#include "io/file_util.h"

#include <OpenImageIO/imageio.h>

#include <algorithm>
#include <cctype>
#include <memory>
#include <system_error>

namespace cre::io {
namespace {

enum class FileFormat { Exr, Tiff, Png, Jpeg };

std::optional<FileFormat> formatOf(const std::filesystem::path& path) {
    const std::u8string raw = path.extension().u8string();
    std::string extension(raw.begin(), raw.end());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".exr") {
        return FileFormat::Exr;
    }
    if (extension == ".tif" || extension == ".tiff") {
        return FileFormat::Tiff;
    }
    if (extension == ".png") {
        return FileFormat::Png;
    }
    if (extension == ".jpg" || extension == ".jpeg") {
        return FileFormat::Jpeg;
    }
    return std::nullopt;
}

// OpenImageIO's name for each format (ImageOutput::create takes it in place of a file
// name, so the temporary file's extension does not matter).
const char* oiioFormatName(FileFormat format) {
    switch (format) {
    case FileFormat::Exr: return "openexr";
    case FileFormat::Tiff: return "tiff";
    case FileFormat::Png: return "png";
    case FileFormat::Jpeg: return "jpeg";
    }
    return "";
}

// OpenImageIO takes and gives UTF-8 file names on every platform.
std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

OIIO::TypeDesc oiioType(PixelType type) {
    switch (type) {
    case PixelType::UInt8: return OIIO::TypeDesc::UINT8;
    case PixelType::UInt16: return OIIO::TypeDesc::UINT16;
    case PixelType::Float32: return OIIO::TypeDesc::FLOAT;
    }
    return OIIO::TypeDesc::FLOAT;
}

// What a file holds, as an Image's sample type: 8 and 16 bits stay integers; halves,
// floats, doubles and other integer widths become floats. A file whose channels differ
// in type (an EXR may mix half and float) is read as floats.
PixelType pixelTypeOf(const OIIO::ImageSpec& spec) {
    if (!spec.channelformats.empty()) {
        for (const OIIO::TypeDesc& channel : spec.channelformats) {
            if (channel != spec.channelformats.front()) {
                return PixelType::Float32;
            }
        }
    }
    const OIIO::TypeDesc format = spec.channelformats.empty() ? spec.format : spec.channelformats.front();
    if (format == OIIO::TypeDesc::UINT8) {
        return PixelType::UInt8;
    }
    if (format == OIIO::TypeDesc::UINT16) {
        return PixelType::UInt16;
    }
    return PixelType::Float32;
}

// The file's colour space tag, read loosely: OpenImageIO's names ("sRGB",
// "srgb_rec709_scene", "lin_rec709", "linear", ...) and the usual OCIO ones. A file with
// no tag, or one this does not know, gets its format's convention (image_io.h).
ColorSpace colorSpaceOf(const OIIO::ImageSpec& spec, PixelType type) {
    std::string name = spec.get_string_attribute("oiio:ColorSpace");
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name.starts_with("lin") || name.find("linear") != std::string::npos || name == "acescg") {
        return ColorSpace::Linear;
    }
    if (name.find("srgb") != std::string::npos) {
        return ColorSpace::Srgb;
    }
    return type == PixelType::Float32 ? ColorSpace::Linear : ColorSpace::Srgb;
}

// The pending error of `input` (or of the library, before a file is open), with the
// file named; reading it also clears it, as OpenImageIO asks.
template <typename Stream>
std::string failure(const std::filesystem::path& path, const char* what, Stream* stream) {
    std::string detail = stream != nullptr ? stream->geterror() : OIIO::geterror();
    if (detail.empty()) {
        detail = "no reason given";
    }
    return std::string(what) + " " + detail::displayPath(path) + ": " + detail;
}

} // namespace

bool isImageFileExtension(const std::filesystem::path& path) { return formatOf(path).has_value(); }

ImageReadResult readImage(const std::filesystem::path& path) {
    ImageReadResult result;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        result.error = "cannot open " + detail::displayPath(path) + ": no such file";
        return result;
    }
    // Samples exactly as stored: OpenImageIO would otherwise multiply colour by an
    // unassociated alpha (PNG, TIFF) on reading and divide on writing.
    OIIO::ImageSpec config;
    config.attribute("oiio:UnassociatedAlpha", 1);
    std::unique_ptr<OIIO::ImageInput> input = OIIO::ImageInput::open(utf8(path), &config);
    if (!input) {
        result.error = failure<OIIO::ImageInput>(path, "cannot read", nullptr);
        return result;
    }
    const OIIO::ImageSpec& spec = input->spec();
    if (spec.depth > 1) {
        result.error = detail::displayPath(path) + " is a volume image; Cré reads flat images only";
        return result;
    }
    if (spec.nchannels > Image::kMaxChannels) {
        result.error = detail::displayPath(path) + " has " + std::to_string(spec.nchannels) +
                       " channels; Cré reads images of 1 to 4 (grey, grey and alpha, RGB, RGBA)";
        return result;
    }
    const PixelType type = pixelTypeOf(spec);
    std::string error;
    std::optional<Image> image =
        Image::create(spec.width, spec.height, spec.nchannels, type, error, colorSpaceOf(spec, type));
    if (!image) {
        result.error = detail::displayPath(path) + ": " + error;
        return result;
    }
    if (!input->read_image(0, 0, 0, spec.nchannels, oiioType(type), image->data())) {
        result.error = failure(path, "cannot read", input.get());
        return result;
    }
    input->close();
    // A pending error must be taken, or OpenImageIO reports it at exit.
    (void)input->geterror();
    result.image = std::move(*image);
    return result;
}

std::string writeImage(const std::filesystem::path& path, const Image& image,
                       const ImageWriteOptions& options) {
    const std::optional<FileFormat> format = formatOf(path);
    if (!format) {
        return "cannot write " + detail::displayPath(path) +
               ": the file name must end in .exr, .tif, .tiff, .png, .jpg or .jpeg";
    }
    if (image.empty()) {
        return "cannot write " + detail::displayPath(path) + ": the image is empty";
    }
    OIIO::TypeDesc stored = oiioType(image.type());
    std::string compression;
    switch (*format) {
    case FileFormat::Exr:
        stored = options.exrPixel == ExrPixel::Half ? OIIO::TypeDesc::HALF : OIIO::TypeDesc::FLOAT;
        compression = options.exrCompression == ExrCompression::Piz ? "piz" : "zip";
        break;
    case FileFormat::Tiff: compression = "zip"; break;
    case FileFormat::Png:
        if (image.type() == PixelType::Float32) {
            return "cannot write " + detail::displayPath(path) +
                   ": PNG holds 8-bit or 16-bit samples, and this image holds floats";
        }
        break;
    case FileFormat::Jpeg:
        if (image.type() != PixelType::UInt8 || (image.channels() != 1 && image.channels() != 3)) {
            return "cannot write " + detail::displayPath(path) +
                   ": JPEG holds 8-bit grey or RGB images, and this one is " + pixelTypeName(image.type()) +
                   " with " + std::to_string(image.channels()) + " channels";
        }
        compression = "jpeg:95";
        break;
    }

    OIIO::ImageSpec spec(image.width(), image.height(), image.channels(), stored);
    if (!compression.empty()) {
        spec.attribute("compression", compression);
    }
    spec.attribute("oiio:UnassociatedAlpha", 1);
    spec.attribute("oiio:ColorSpace",
                   image.colorSpace() == ColorSpace::Srgb ? "srgb_rec709_scene" : "lin_rec709_scene");

    std::filesystem::path temporary = path;
    temporary += ".tmp";
    std::unique_ptr<OIIO::ImageOutput> output = OIIO::ImageOutput::create(oiioFormatName(*format));
    if (!output) {
        return failure<OIIO::ImageOutput>(path, "cannot write", nullptr);
    }
    const bool written = output->open(utf8(temporary), spec) &&
                         output->write_image(oiioType(image.type()), image.data()) && output->close();
    if (!written) {
        std::string message = failure(path, "cannot write", output.get());
        output.reset();
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return message;
    }
    output.reset();
    std::error_code ec;
    std::filesystem::rename(temporary, path, ec);
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return "cannot write " + detail::displayPath(path) + ": " + ec.message();
    }
    return {};
}

} // namespace cre::io
