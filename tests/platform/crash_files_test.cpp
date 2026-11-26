// The crash directory's names and pruning (platform/crash_files.h; ADR-028, LESSON-BUG-011):
// files are numbered, and the numbers, not the clock, decide which are kept.

#include "platform/crash_files.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

namespace fs = std::filesystem;
using cumadh::platform::detail::crashFilePath;
using cumadh::platform::detail::crashSequence;
using cumadh::platform::detail::prepareCrashDirectory;

namespace {

// A fresh, empty folder, removed at the end.
struct TempFolder {
    fs::path path;
    TempFolder() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("cumadh_crash_files_" + std::to_string(stamp));
        fs::create_directories(path);
    }
    ~TempFolder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    void touch(const std::string& name) const { std::ofstream(path / name) << "crash"; }
    std::set<std::string> names() const {
        std::set<std::string> found;
        for (const auto& entry : fs::directory_iterator(path)) {
            found.insert(entry.path().filename().string());
        }
        return found;
    }
};

} // namespace

TEST_CASE("Crash files: the sequence number in a name", "[platform][crash-files]") {
    CHECK(crashSequence("cumadh-000001-20261010-101500-1234.dmp") == 1u);
    CHECK(crashSequence("cumadh-000042-20261010-101500-1234.txt") == 42u);
    CHECK(crashSequence("cumadh-1234567-20261010-101500-1.dmp") == 1234567u);
    // Named by the clock before numbering: the oldest.
    CHECK(crashSequence("cumadh-20261009-235959-4321.dmp") == 0u);
    CHECK_FALSE(crashSequence("cumadh-000001-20261010-101500-1234.log").has_value());
    CHECK_FALSE(crashSequence("other-000001.dmp").has_value());
    CHECK_FALSE(crashSequence("cumadh-notes.txt").has_value());
    CHECK_FALSE(crashSequence("cumadh-.dmp").has_value());
}

TEST_CASE("Crash files: the next file is numbered after the highest", "[platform][crash-files]") {
    const TempFolder folder;
    const std::string first = crashFilePath(folder.path, ".dmp").filename().string();
    CHECK(first.rfind("cumadh-000001-", 0) == 0);
    CHECK(first.ends_with(".dmp"));
    CHECK(crashSequence(first) == 1u);

    folder.touch("cumadh-20261009-235959-4321.dmp"); // before numbering
    folder.touch("cumadh-000007-20261009-090000-11.txt");
    folder.touch("cumadh-000003-20261009-120000-12.dmp");
    CHECK(crashSequence(crashFilePath(folder.path, ".txt").filename().string()) == 8u);
}

TEST_CASE("Crash files: pruning keeps the highest numbers, whatever the clock said",
          "[platform][crash-files]") {
    const TempFolder folder;
    // The clock stepped back an hour between the second and the third crash: by their times,
    // the newest two files would be 000002 and 000001.
    folder.touch("cumadh-000001-20261009-110000-1.dmp");
    folder.touch("cumadh-000002-20261009-113000-2.dmp");
    folder.touch("cumadh-000003-20261009-100500-3.dmp");
    folder.touch("cumadh-000004-20261009-101000-4.txt");
    folder.touch("cumadh-20261009-235959-9.dmp"); // before numbering: the oldest of all
    folder.touch("notes.txt");                    // not a crash file: left alone
    prepareCrashDirectory(folder.path, 2);
    CHECK(folder.names() == std::set<std::string>{"cumadh-000003-20261009-100500-3.dmp",
                                                  "cumadh-000004-20261009-101000-4.txt", "notes.txt"});
    // The next crash goes after them.
    CHECK(crashSequence(crashFilePath(folder.path, ".dmp").filename().string()) == 5u);
}

TEST_CASE("Crash files: the folder is created when missing", "[platform][crash-files]") {
    const TempFolder folder;
    const fs::path crashes = folder.path / "crashes";
    prepareCrashDirectory(crashes, 5);
    CHECK(fs::is_directory(crashes));
}
