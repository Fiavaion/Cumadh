// The brush preset library (PRD M3 "Brush presets: save/load/export as JSON; default
// library matching Mudbox names").

#include "sculpt/brush_library.h"

#include "sculpt/ops/brush_op.h"

#include "library_test_support.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

using namespace cumadh;
using namespace cumadh::sculpt;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("Brush library: the default library is one preset per brush, from the brush defaults",
          "[brush][library]") {
    const BrushLibrary library = defaultBrushLibrary();
    REQUIRE(library.presets.size() == kBrushKindCount);
    for (std::size_t i = 0; i < kBrushKindCount; ++i) {
        const auto kind = static_cast<BrushKind>(i);
        INFO(brushId(kind));
        // The same numbers as the brushes' own defaults, in MUDBOX_PARITY §3's order.
        CHECK(library.presets[i] == defaultBrushPreset(kind));
        CHECK(library.presets[i].brush == brushId(kind));
    }
    const std::vector<std::string> names = {"Sculpt", "Smooth", "Grab",    "Pinch",   "Flatten", "Foamy",
                                            "Spray",  "Repeat", "Imprint", "Wax",     "Scrape",  "Fill",
                                            "Knife",  "Smear",  "Bulge",   "Amplify", "Contrast"};
    for (std::size_t i = 0; i < names.size(); ++i) {
        CHECK(library.presets[i].name == names[i]);
    }
    REQUIRE(library.find("Wax") != nullptr);
    CHECK(library.find("Wax")->brush == "wax");
    CHECK(library.find("wax") == nullptr);
}

TEST_CASE("Brush library: a taken name gets the Eye_02 suffix", "[brush][library]") {
    BrushLibrary library = defaultBrushLibrary();
    BrushPreset wax = defaultBrushPreset(BrushKind::Wax);
    CHECK(library.add(wax) == "Wax_02");
    CHECK(library.add(wax) == "Wax_03");
    wax.name = "Wax_02";
    CHECK(library.add(wax) == "Wax_02_02");
    wax.name = "Soft wax";
    CHECK(library.add(wax) == "Soft wax");
    wax.name = "";
    CHECK(library.add(wax) == "Preset");
    CHECK(library.presets.size() == kBrushKindCount + 5);
}

TEST_CASE("Brush library: file stems", "[brush][library]") {
    CHECK(presetFileStem("Sculpt") == "sculpt");
    CHECK(presetFileStem("Wax, soft (2)") == "wax_soft_2");
    CHECK(presetFileStem("  --Knife--  ") == "knife");
    CHECK(presetFileStem("\xc3\x89"
                         "clat") == "clat"); // non-ASCII letters are dropped
    CHECK(presetFileStem("!!!") == "preset");
    CHECK(presetFileStem("CON") == "con_");
    CHECK(presetFileStem("com1") == "com1_");
    CHECK(presetFileStem("com10") == "com10");
}

TEST_CASE("Brush library: save and load round-trip, names and order kept", "[brush][library]") {
    BrushLibrary library = defaultBrushLibrary();
    BrushPreset edited = defaultBrushPreset(BrushKind::Wax);
    edited.name = "wax"; // differs from "Wax" only in case: its file must not collide
    edited.strength = 61.5f;
    edited.stamp.enabled = true;
    edited.stamp.image = "Skin Pores";
    edited.stamp.rotation = StampRotation::Random;
    edited.stencil.enabled = true;
    edited.stencil.image = "Rocks";
    edited.stencil.opacity = 0.5f;
    REQUIRE(library.add(edited) == "wax");

    test::TempFolder folder("cumadh_brush_library");
    std::string error;
    REQUIRE(saveBrushLibrary(library, folder.path() / "brushes", error));
    CHECK(std::filesystem::is_regular_file(folder.path() / "brushes" / "wax.json"));
    CHECK(std::filesystem::is_regular_file(folder.path() / "brushes" / "wax_02.json"));

    const std::optional<BrushLibraryLoad> load = loadBrushLibrary(folder.path() / "brushes", error);
    INFO(error);
    REQUIRE(load);
    CHECK(load->warnings.empty());
    REQUIRE(load->library.presets.size() == library.presets.size());
    for (std::size_t i = 0; i < library.presets.size(); ++i) {
        INFO(library.presets[i].name);
        CHECK(load->library.presets[i] == library.presets[i]);
    }
}

TEST_CASE("Brush library: a broken preset is skipped with a warning, a broken index fails",
          "[brush][library]") {
    test::TempFolder folder("cumadh_brush_library_broken");
    std::string error;
    REQUIRE(saveBrushLibrary(defaultBrushLibrary(), folder.path(), error));
    REQUIRE(
        test::writeFile(folder.path() / "smooth.json", R"({"format": "cumadh-brush-preset", "version": 9})"));
    std::filesystem::remove(folder.path() / "grab.json");

    const std::optional<BrushLibraryLoad> load = loadBrushLibrary(folder.path(), error);
    INFO(error);
    REQUIRE(load);
    CHECK(load->library.presets.size() == kBrushKindCount - 2);
    REQUIRE(load->warnings.size() == 2);
    CHECK_THAT(load->warnings[0], ContainsSubstring("smooth.json: skipped"));
    CHECK_THAT(load->warnings[1], ContainsSubstring("grab.json: skipped"));
    CHECK(load->library.find("Smooth") == nullptr);
    CHECK(load->library.find("Pinch") != nullptr);

    REQUIRE(test::writeFile(folder.path() / "index.json",
                            R"({"format": "cumadh-brush-library", "version": 1, "presets": ["../x.json"]})"));
    CHECK_FALSE(loadBrushLibrary(folder.path(), error));
    CHECK_THAT(error, ContainsSubstring("\"presets\" must list .json file names"));
    REQUIRE(
        test::writeFile(folder.path() / "index.json", R"({"format": "cumadh-brush-preset", "version": 1})"));
    CHECK_FALSE(loadBrushLibrary(folder.path(), error));
    CHECK_THAT(error, ContainsSubstring("not a brush library"));
    CHECK_FALSE(loadBrushLibrary(folder.path() / "absent", error));
}

TEST_CASE("Brush library: a duplicate name in a loaded library is renamed with a warning",
          "[brush][library]") {
    test::TempFolder folder("cumadh_brush_library_duplicate");
    std::string error;
    REQUIRE(exportBrushPreset(defaultBrushPreset(BrushKind::Wax), folder.path() / "one.json", error));
    REQUIRE(exportBrushPreset(defaultBrushPreset(BrushKind::Wax), folder.path() / "two.json", error));
    REQUIRE(test::writeFile(
        folder.path() / "index.json",
        R"({"format": "cumadh-brush-library", "version": 1, "presets": ["one.json", "two.json"]})"));
    const std::optional<BrushLibraryLoad> load = loadBrushLibrary(folder.path(), error);
    REQUIRE(load);
    REQUIRE(load->library.presets.size() == 2);
    CHECK(load->library.presets[1].name == "Wax_02");
    REQUIRE(load->warnings.size() == 1);
    CHECK_THAT(load->warnings[0], ContainsSubstring("renamed \"Wax_02\""));
}

TEST_CASE("Brush library: export and import one preset", "[brush][library]") {
    test::TempFile file("cumadh_brush_export", ".json");
    BrushPreset preset = defaultBrushPreset(BrushKind::Knife);
    preset.stamp.enabled = true;
    preset.stamp.image = "Cracks";
    std::string error;
    REQUIRE(exportBrushPreset(preset, file.path(), error));

    BrushLibrary library = defaultBrushLibrary();
    const std::optional<std::string> name = importBrushPreset(library, file.path(), error);
    INFO(error);
    REQUIRE(name);
    CHECK(*name == "Knife_02"); // the library already has a Knife
    BrushPreset expected = preset;
    expected.name = "Knife_02";
    CHECK(library.presets.back() == expected);

    // A version 1 file imports too, migrated (PRD D11).
    REQUIRE(
        test::writeFile(file.path(), R"({"format": "cumadh-brush-preset", "version": 1, "name": "Pinch"})"));
    const std::optional<std::string> old = importBrushPreset(library, file.path(), error);
    REQUIRE(old);
    CHECK(library.presets.back().brush == "pinch");

    CHECK_FALSE(importBrushPreset(library, file.path().string() + ".absent", error));
    CHECK_THAT(error, ContainsSubstring("could not open"));
}

TEST_CASE("Brush library: replacing it removes the files of presets that are gone", "[brush][library]") {
    BrushLibrary previous;
    BrushPreset a = defaultBrushPreset(BrushKind::Wax);
    a.name = "First";
    previous.add(a);
    a.name = "Second";
    previous.add(a);
    test::TempFolder folder("cumadh_brush_library_replace");
    const std::filesystem::path brushes = folder.path() / "brushes";
    std::string error;
    REQUIRE(replaceBrushLibrary({}, previous, brushes, error));

    BrushLibrary next = previous;
    next.presets.erase(next.presets.begin());
    REQUIRE(replaceBrushLibrary(previous, next, brushes, error));
    CHECK_FALSE(std::filesystem::exists(brushes / "first.json"));
    CHECK_FALSE(std::filesystem::exists(folder.path() / "brushes.saving"));
    const std::optional<BrushLibraryLoad> load = loadBrushLibrary(brushes, error);
    REQUIRE(load);
    REQUIRE(load->library.presets.size() == 1);
    CHECK(load->library.presets[0] == next.presets[0]);
}

// Audit 2026-11-25 H2: the old files were deleted before the new ones were written.
TEST_CASE("Brush library: a replace that fails leaves the old library readable", "[brush][library]") {
    BrushLibrary previous;
    BrushPreset a = defaultBrushPreset(BrushKind::Wax);
    a.name = "Kept";
    previous.add(a);
    test::TempFolder folder("cumadh_brush_library_replace_fails");
    const std::filesystem::path brushes = folder.path() / "brushes";
    std::string error;
    REQUIRE(replaceBrushLibrary({}, previous, brushes, error));

    // A folder where the new preset's file must go: the move into place fails.
    std::filesystem::create_directories(brushes / "blocked.json" / "inside");
    BrushLibrary next = previous;
    a.name = "Blocked";
    next.add(a);
    CHECK_FALSE(replaceBrushLibrary(previous, next, brushes, error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(std::filesystem::exists(folder.path() / "brushes.saving"));

    const std::optional<BrushLibraryLoad> load = loadBrushLibrary(brushes, error);
    REQUIRE(load);
    REQUIRE(load->library.presets.size() == 1);
    CHECK(load->library.presets[0] == previous.presets[0]);
}
