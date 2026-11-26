// Flushing a written file to the disk (platform/file_sync.h; review F1, ADR-028).

#include "io/temp_file.h"
#include "platform/file_sync.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>
#include <string>

TEST_CASE("A written file can be flushed to the disk, and keeps its bytes", "[platform][file-sync]") {
    const cumadh::test::TempFile file("cumadh_file_sync", ".bin");
    REQUIRE(cumadh::test::writeFile(file.path(), "autosave bytes"));
    CHECK(cumadh::platform::flushFileToDisk(file.path()).empty());
    std::ifstream in(file.path(), std::ios::binary);
    const std::string read((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(read == "autosave bytes");
}

TEST_CASE("Flushing a file that is not there says why", "[platform][file-sync]") {
    const cumadh::test::TempFile missing("cumadh_file_sync_missing", ".bin");
    CHECK_FALSE(cumadh::platform::flushFileToDisk(missing.path()).empty());
}
