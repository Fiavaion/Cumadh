// The hotkey map: defaults, remapping, conflicts, persistence, import and export
// (PRD M1 "hotkeys remappable and persisted", MUDBOX_PARITY §8).

#include "core/input/hotkey_map.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using cumadh::input::HotkeyMap;
using cumadh::input::normalizeShortcut;

namespace {

HotkeyMap sampleMap() {
    HotkeyMap map;
    map.addAction("view.frameSelected", "F");
    map.addAction("view.frameAll", "A");
    map.addAction("view.wireframe", "W");
    map.addAction("camera.store1", "Ctrl+1");
    map.addAction("view.front", "Num+1");
    map.addAction("file.import", "");
    return map;
}

} // namespace

TEST_CASE("Shortcut text is normalised", "[hotkeys]") {
    CHECK(normalizeShortcut("a") == "A");
    CHECK(normalizeShortcut("shift+ctrl+a") == "Ctrl+Shift+A");
    CHECK(normalizeShortcut("Control+Alt+Del") == "Ctrl+Alt+Del");
    CHECK(normalizeShortcut(" num+7 ") == "Num+7");
    CHECK(normalizeShortcut("Ctrl++") == "Ctrl++");
    CHECK(normalizeShortcut("Ctrl+,") == "Ctrl+,");
    CHECK(normalizeShortcut("ctrl+k, ctrl+c") == "Ctrl+K, Ctrl+C");
    CHECK(normalizeShortcut("space") == "Space");
    CHECK(normalizeShortcut("") == "");
}

TEST_CASE("Defaults, remapping and reset", "[hotkeys]") {
    HotkeyMap map = sampleMap();
    CHECK(map.shortcut("view.frameAll") == "A");
    CHECK(map.contains("file.import"));
    CHECK(map.shortcut("file.import").empty());
    CHECK(map.actionIds().front() == "view.frameSelected");

    CHECK(map.setShortcut("view.frameAll", "shift+a"));
    CHECK(map.shortcut("view.frameAll") == "Shift+A");
    CHECK(map.defaultShortcut("view.frameAll") == "A");
    CHECK_FALSE(map.setShortcut("no.such.action", "B"));

    map.resetToDefault("view.frameAll");
    CHECK(map.shortcut("view.frameAll") == "A");
    map.setShortcut("view.wireframe", "");
    map.setShortcut("view.front", "Q");
    map.resetAllToDefaults();
    CHECK(map.shortcut("view.wireframe") == "W");
    CHECK(map.shortcut("view.front") == "Num+1");
}

TEST_CASE("Conflicts are detected", "[hotkeys]") {
    HotkeyMap map = sampleMap();
    CHECK(map.conflicts().empty());
    CHECK(map.actionsUsing("a") == std::vector<std::string>{"view.frameAll"});
    CHECK(map.actionsUsing("A", "view.frameAll").empty());
    CHECK(map.actionsUsing("").empty()); // no shortcut never conflicts

    map.setShortcut("view.wireframe", "a");
    map.setShortcut("file.import", "Ctrl+1");
    const auto conflicts = map.conflicts();
    REQUIRE(conflicts.size() == 2);
    CHECK(conflicts[0].shortcut == "A");
    CHECK(conflicts[0].actionIds == std::vector<std::string>{"view.frameAll", "view.wireframe"});
    CHECK(conflicts[1].shortcut == "Ctrl+1");
    CHECK(conflicts[1].actionIds == std::vector<std::string>{"camera.store1", "file.import"});

    // Numpad 1 is a different key from 1 and from Ctrl+1.
    map.setShortcut("view.frameSelected", "1");
    CHECK(map.actionsUsing("Num+1") == std::vector<std::string>{"view.front"});
}

TEST_CASE("Export then import restores every binding", "[hotkeys]") {
    HotkeyMap edited = sampleMap();
    edited.setShortcut("view.frameAll", "Ctrl+Shift+F");
    edited.setShortcut("view.wireframe", "");
    const std::string exported = edited.toJson();

    HotkeyMap fresh = sampleMap();
    std::string error;
    std::vector<std::string> ignored;
    REQUIRE(fresh.applyJson(exported, error, &ignored));
    CHECK(ignored.empty());
    for (const std::string& id : edited.actionIds()) {
        CHECK(fresh.shortcut(id) == edited.shortcut(id));
    }
}

TEST_CASE("Import keeps unnamed actions, reports unknown ones, rejects bad files", "[hotkeys]") {
    HotkeyMap map = sampleMap();
    std::string error;
    std::vector<std::string> ignored;
    REQUIRE(map.applyJson(R"({"format": "cumadh-hotkeys", "version": 1,
        "hotkeys": {"view.frameAll": "B", "old.command": "X"}})",
                          error, &ignored));
    CHECK(map.shortcut("view.frameAll") == "B");
    CHECK(map.shortcut("view.wireframe") == "W"); // not in the file: unchanged
    CHECK(ignored == std::vector<std::string>{"old.command"});

    const HotkeyMap before = map;
    CHECK_FALSE(map.applyJson(
        R"({"format": "cumadh-hotkeys", "version": 1, "hotkeys": {"view.frameAll": 5}})", error));
    CHECK(error.find("must be a string") != std::string::npos);
    CHECK_FALSE(map.applyJson(R"({"format": "something-else", "version": 1, "hotkeys": {}})", error));
    CHECK_FALSE(map.applyJson(R"({"format": "cumadh-hotkeys", "version": 7, "hotkeys": {}})", error));
    CHECK_FALSE(map.applyJson("{not json", error));
    CHECK(map.toJson() == before.toJson()); // failed imports change nothing
}

TEST_CASE("Hotkeys persist to a file and load back", "[hotkeys]") {
    cumadh::test::TempFile file("cumadh_hotkeys", ".json");
    HotkeyMap saved = sampleMap();
    saved.setShortcut("camera.store1", "Alt+1");
    std::string error;
    REQUIRE(saved.save(file.path(), error));

    HotkeyMap loaded = sampleMap();
    REQUIRE(loaded.load(file.path(), error));
    CHECK(loaded.shortcut("camera.store1") == "Alt+1");
    CHECK(loaded.toJson() == saved.toJson());

    HotkeyMap missing = sampleMap();
    CHECK_FALSE(missing.load(file.path().string() + ".absent", error));
    CHECK(error.find("could not open") != std::string::npos);
}

TEST_CASE("The comma key is bindable, alone and in sequences", "[hotkeys]") {
    CHECK(normalizeShortcut(",") == ",");
    CHECK(normalizeShortcut(" , ") == ",");
    CHECK(normalizeShortcut("Ctrl+K, ,") == "Ctrl+K, ,");
    CHECK(normalizeShortcut(",, A") == ",, A");
    CHECK(normalizeShortcut("ctrl+,, ctrl+k") == "Ctrl+,, Ctrl+K");

    HotkeyMap map = sampleMap();
    REQUIRE(map.setShortcut("file.import", ","));
    CHECK(map.shortcut("file.import") == ",");
    CHECK(map.actionsUsing(",") == std::vector<std::string>{"file.import"});
}

TEST_CASE("Equivalent spellings of a key are the same shortcut", "[hotkeys]") {
    CHECK(normalizeShortcut("Ctrl+pgup") == "Ctrl+PgUp");
    CHECK(normalizeShortcut("ctrl+PAGEUP") == "Ctrl+PgUp");
    CHECK(normalizeShortcut("escape") == "Esc");
    CHECK(normalizeShortcut("Shift+delete") == "Shift+Del");
    CHECK(normalizeShortcut("f5") == "F5");
    CHECK(normalizeShortcut("SPACE") == "Space");

    HotkeyMap map = sampleMap();
    map.setShortcut("view.frameAll", "Ctrl+PgUp");
    map.setShortcut("view.wireframe", "Ctrl+pgup");
    CHECK(map.actionsUsing("CTRL+PGUP", "view.frameAll") == std::vector<std::string>{"view.wireframe"});
    const auto conflicts = map.conflicts();
    REQUIRE(conflicts.size() == 1);
    CHECK(conflicts[0].actionIds == std::vector<std::string>{"view.frameAll", "view.wireframe"});
}

TEST_CASE("Clearing conflicts keeps the first binding and clears the later ones", "[hotkeys]") {
    HotkeyMap map = sampleMap();
    std::string error;
    REQUIRE(map.applyJson(R"({"format": "cumadh-hotkeys", "version": 1,
        "hotkeys": {"view.wireframe": "F", "file.import": "f", "camera.store1": "Ctrl+1"}})",
                          error));
    const auto cleared = map.clearConflicts();
    REQUIRE(cleared.size() == 1);
    CHECK(cleared[0].shortcut == "F");
    CHECK(cleared[0].actionIds ==
          std::vector<std::string>{"view.frameSelected", "view.wireframe", "file.import"});
    CHECK(map.shortcut("view.frameSelected") == "F");
    CHECK(map.shortcut("view.wireframe").empty());
    CHECK(map.shortcut("file.import").empty());
    CHECK(map.shortcut("camera.store1") == "Ctrl+1");
    CHECK(map.conflicts().empty());
    CHECK(map.clearConflicts().empty());
}

TEST_CASE("Hotkey files over 1 MiB are refused", "[hotkeys]") {
    cumadh::test::TempFile file("cumadh_hotkeys_large", ".json");
    // A valid hotkey file, padded with whitespace past the limit.
    const std::string text =
        R"({"format": "cumadh-hotkeys", "version": 1, "hotkeys": {"view.frameAll": "B"}})" +
        std::string(1024 * 1024, ' ');
    REQUIRE(cumadh::test::writeFile(file.path(), text));
    HotkeyMap map = sampleMap();
    std::string error;
    CHECK_FALSE(map.load(file.path(), error));
    CHECK(error.find("too large") != std::string::npos);
    CHECK(map.shortcut("view.frameAll") == "A");
}
