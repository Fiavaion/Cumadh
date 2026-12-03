// cumadh_brush_thumbnails: draws the brush thumbnails of the Sculpt Tools and Paint Tools
// trays (UI overhaul S4; MUDBOX_PARITY §3 and §9) with Cumadh's own sculpt and paint code,
// and writes or checks assets/brush_thumbnails (assets/README.md).
//
//   cumadh_brush_thumbnails [--assets <dir>]           writes <dir>/brush_thumbnails/{sculpt,paint}/<id>.png
//   cumadh_brush_thumbnails [--assets <dir>] --check   fails if a committed file differs
//
// <dir> defaults to the repository's assets folder. The check redraws every thumbnail in
// memory and compares it with the committed PNG per pixel, within a tolerance (kTolerance,
// below) that absorbs a compiler's or a maths library's different rounding but not a
// changed brush, stroke or renderer: it lists every brush whose picture differs.

#include "io/image/image_io.h"
#include "paint_thumbnails.h"
#include "sculpt_thumbnails.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

using namespace cumadh;
using namespace cumadh::thumbnails;

namespace {

// A pixel matches if no channel differs by more than kChannelTolerance (of 255); a picture
// matches if at most kMismatchShare of its pixels do not. The sculpt code is bit-exact across
// compilers (cumadh_set_deterministic_fp), but the shading calls std::pow, std::sin and
// std::sqrt, whose last bits may differ between maths libraries: that moves a channel by a
// code at most, and rarely. A changed brush moves hundreds of pixels by much more.
constexpr int kChannelTolerance = 2;
constexpr double kMismatchShare = 0.005;

// Pixels of `expected` and `actual` (both 8-bit RGBA, same size) that differ by more than
// the tolerance; -1 if the images are not comparable.
long long mismatchedPixels(const Image& expected, const Image& actual) {
    if (expected.width() != actual.width() || expected.height() != actual.height() ||
        expected.channels() != 4 || actual.channels() != 4 || expected.uint8Samples() == nullptr ||
        actual.uint8Samples() == nullptr) {
        return -1;
    }
    const std::vector<uint8_t>& a = *expected.uint8Samples();
    const std::vector<uint8_t>& b = *actual.uint8Samples();
    long long mismatched = 0;
    for (std::size_t p = 0; p < a.size(); p += 4) {
        int worst = 0;
        for (std::size_t c = 0; c < 4; ++c) {
            worst = std::max(worst, std::abs(static_cast<int>(a[p + c]) - static_cast<int>(b[p + c])));
        }
        mismatched += worst > kChannelTolerance ? 1 : 0;
    }
    return mismatched;
}

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path assets = CUMADH_ASSETS_DIR;
    bool check = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--check") == 0) {
            check = true;
        } else if (std::strcmp(argv[i], "--assets") == 0 && i + 1 < argc) {
            assets = argv[++i];
        } else {
            std::fprintf(stderr, "usage: cumadh_brush_thumbnails [--assets <dir>] [--check]\n");
            return 2;
        }
    }

    struct Set {
        const char* folder;
        std::vector<Thumbnail> thumbnails;
    };
    Set sets[2] = {{"sculpt", {}}, {"paint", {}}};
    std::string error;
    if (!renderSculptThumbnails(assets, sets[0].thumbnails, error) ||
        !renderPaintThumbnails(sets[1].thumbnails, error)) {
        std::fprintf(stderr, "cumadh_brush_thumbnails: %s\n", error.c_str());
        return 1;
    }

    std::vector<std::string> differing;
    for (const Set& set : sets) {
        const std::filesystem::path folder = assets / "brush_thumbnails" / set.folder;
        if (!check) {
            std::error_code made;
            std::filesystem::create_directories(folder, made);
        }
        for (const Thumbnail& thumbnail : set.thumbnails) {
            const std::filesystem::path file = folder / (thumbnail.id + ".png");
            const std::string name = std::string(set.folder) + "/" + thumbnail.id;
            if (!check) {
                const std::string written = io::writeImage(file, thumbnail.image);
                if (!written.empty()) {
                    std::fprintf(stderr, "cumadh_brush_thumbnails: %s\n", written.c_str());
                    return 1;
                }
                std::printf("wrote %s\n", file.string().c_str());
                continue;
            }
            const io::ImageReadResult committed = io::readImage(file);
            if (!committed.ok()) {
                differing.push_back(name + " (" + committed.error + ")");
                continue;
            }
            const long long mismatched = mismatchedPixels(committed.image, thumbnail.image);
            const double allowed = kMismatchShare * static_cast<double>(thumbnail.image.width()) *
                                   static_cast<double>(thumbnail.image.height());
            if (mismatched < 0 || static_cast<double>(mismatched) > allowed) {
                differing.push_back(name + (mismatched < 0
                                                ? " (not a 128 x 128 RGBA PNG)"
                                                : " (" + std::to_string(mismatched) + " pixels differ)"));
            }
        }
    }
    if (!differing.empty()) {
        std::fprintf(stderr, "brush thumbnails differ from what cumadh_brush_thumbnails draws:\n");
        for (const std::string& name : differing) {
            std::fprintf(stderr, "  %s\n", name.c_str());
        }
        std::fprintf(
            stderr,
            "regenerate them with cumadh_brush_thumbnails (assets/README.md) and review the images\n");
        return 1;
    }
    if (check) {
        std::printf("brush thumbnails match (%zu sculpt, %zu paint)\n", sets[0].thumbnails.size(),
                    sets[1].thumbnails.size());
    }
    return 0;
}
