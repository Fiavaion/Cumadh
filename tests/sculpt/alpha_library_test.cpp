// Stamp and stencil libraries (MUDBOX_PARITY §5 "Library panel of image alphas ...;
// user folders") and the default libraries in assets/ (tools/gen_stamps.py).

#include "sculpt/alpha_library.h"

#include "library_test_support.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

using namespace cumadh;
using namespace cumadh::sculpt;
using Catch::Matchers::ContainsSubstring;

namespace {

std::filesystem::path assetsDir() { return std::filesystem::path(CUMADH_ASSETS_DIR); }

std::string indexWith(std::string_view entries, std::string_view kind = "stamp") {
    return R"({"format": "cumadh-alpha-library", "version": 1, "kind": ")" + std::string(kind) +
           R"(", "entries": [)" + std::string(entries) + "]}";
}

std::string rejection(std::string_view text) {
    std::string error;
    CHECK_FALSE(parseAlphaLibraryIndex(text, "folder", error));
    return error;
}

} // namespace

TEST_CASE("Alpha library: the default stamp library loads, every file present", "[stamp][library]") {
    std::string error;
    const std::optional<AlphaLibrary> stamps =
        loadAlphaFolder(assetsDir() / "stamps", AlphaKind::Stencil, error);
    INFO(error);
    REQUIRE(stamps);
    CHECK(stamps->kind == AlphaKind::Stamp); // from the index, not the fallback
    REQUIRE(stamps->entries.size() == 11);
    CHECK(stamps->entries.front().name == "Round Soft");
    for (const std::string_view name :
         {"Round Soft", "Square", "Noise", "Crater", "Scales", "Fabric", "Skin Pores", "Wrinkles", "Rocks"}) {
        INFO(name);
        const AlphaEntry* entry = stamps->find(name);
        REQUIRE(entry != nullptr);
        CHECK(std::filesystem::is_regular_file(entry->file));
        CHECK_FALSE(entry->description.empty());
        CHECK_FALSE(entry->tags.empty());
    }
    CHECK(stamps->find("round soft") == nullptr); // names are exact
}

TEST_CASE("Alpha library: the default stencil library loads", "[stencil][library]") {
    std::string error;
    const std::optional<AlphaLibrary> stencils =
        loadAlphaFolder(assetsDir() / "stencils", AlphaKind::Stamp, error);
    INFO(error);
    REQUIRE(stencils);
    CHECK(stencils->kind == AlphaKind::Stencil);
    CHECK(stencils->entries.size() == 6);
    const AlphaEntry* rocks = stencils->find("Rocks");
    REQUIRE(rocks != nullptr);
    CHECK(rocks->file.filename() == "rocks.png");
}

TEST_CASE("Alpha library: malformed indexes are rejected with a reason", "[stamp][library]") {
    CHECK_THAT(rejection("[]"), ContainsSubstring("must be a JSON object"));
    CHECK_THAT(rejection(R"({"format": "cumadh-brush-library", "version": 1})"),
               ContainsSubstring("not an alpha library"));
    CHECK_THAT(rejection(R"({"format": "cumadh-alpha-library", "version": 2})"),
               ContainsSubstring("version"));
    CHECK_THAT(rejection(indexWith("", "brush")), ContainsSubstring("\"kind\""));
    CHECK_THAT(rejection(indexWith(R"({"file": "a.png"})")), ContainsSubstring("entry 1: \"name\""));
    CHECK_THAT(rejection(indexWith(R"({"name": "A", "file": "../a.png"})")),
               ContainsSubstring("entry 1: \"file\""));
    CHECK_THAT(rejection(indexWith(R"({"name": "A", "file": "a.jpg"})")), ContainsSubstring("\"file\""));
    CHECK_THAT(rejection(indexWith(R"({"name": "A", "file": "a.png", "tags": ["x", 1]})")),
               ContainsSubstring("\"tags\""));
    CHECK_THAT(rejection(indexWith(R"({"name": "A", "file": "a.png"}, {"name": "A", "file": "b.png"})")),
               ContainsSubstring("entry 2: the name \"A\" is used twice"));

    std::string error;
    const std::optional<AlphaLibrary> ok =
        parseAlphaLibraryIndex(indexWith(R"({"name": "A", "file": "a.TIFF"})", "stencil"), "folder", error);
    INFO(error);
    REQUIRE(ok);
    CHECK(ok->kind == AlphaKind::Stencil);
    CHECK(ok->entries[0].file == std::filesystem::path("folder") / "a.TIFF");
}

TEST_CASE("Alpha library: an index naming a missing file fails", "[stamp][library]") {
    test::TempFolder folder("cumadh_alpha_missing");
    REQUIRE(test::writeFile(folder.path() / "index.json", indexWith(R"({"name": "A", "file": "a.png"})")));
    std::string error;
    CHECK_FALSE(loadAlphaFolder(folder.path(), AlphaKind::Stamp, error));
    CHECK_THAT(error, ContainsSubstring("missing file a.png"));
}

TEST_CASE("Alpha library: a user folder without an index lists its images", "[stamp][library]") {
    test::TempFolder folder("cumadh_alpha_user");
    for (const char* name : {"b.png", "a.PNG", "a.exr", "notes.txt"}) {
        REQUIRE(test::writeFile(folder.path() / name, "x"));
    }
    std::filesystem::create_directories(folder.path() / "sub.png"); // a folder, not an image
    std::string error;
    const std::optional<AlphaLibrary> library = loadAlphaFolder(folder.path(), AlphaKind::Stencil, error);
    INFO(error);
    REQUIRE(library);
    CHECK(library->kind == AlphaKind::Stencil);
    REQUIRE(library->entries.size() == 3);
    // Sorted by file name; a stem used twice gets the Eye_02 suffix.
    CHECK(library->entries[0].name == "a");
    CHECK(library->entries[0].file.filename() == "a.PNG");
    CHECK(library->entries[1].name == "a_02");
    CHECK(library->entries[2].name == "b");

    CHECK_FALSE(loadAlphaFolder(folder.path() / "nothing", AlphaKind::Stamp, error));
    CHECK_THAT(error, ContainsSubstring("no such folder"));
}
